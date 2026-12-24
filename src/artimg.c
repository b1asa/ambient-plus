/*
 * artimg — decode album artwork and work out its lamp colours, in a short-lived, unprivileged child.
 *
 *   ambientd --art-decode <file> <kia|hyundai> <max_colors> <vivid> <skip_white>
 *       prints one line, "ART <n> <achromatic> <idx>:<share>:<rrggbb> ..." (artpal.h), and exits 0;
 *       anything else (bad file, too big, a crash, a timeout) means "no artwork colours".
 *
 * Artwork comes from the phone, so it is untrusted input to a decoder. The daemon runs as root and holds
 * the lamp, so the decoding never happens in it:
 *   - the daemon forks and execs this with only stdin (/dev/null), stdout (a pipe) and stderr (/dev/null);
 *   - the file is read (at most ART_MAX_FILE bytes) and must start like a JPEG or PNG;
 *   - before decoding: limits on memory, CPU time and file writes, and root drops to the unprivileged
 *     "nobody" user (Android's AID_NOBODY, 9999), checked to be irreversible;
 *   - stb_image (pinned, checksummed) only decodes JPEG and PNG, at most ART_MAX_DIM per side and
 *     ART_MAX_PIXELS in all;
 *   - the daemon parses the one line strictly (art_parse) and kills the child after a timeout.
 */
#include "artpal.h"
#include "wheels.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

#define ART_MAX_FILE (6 * 1024 * 1024)
#define ART_MAX_DIM 4096
#define ART_MAX_PIXELS (3000 * 3000)
#define ART_MEM_LIMIT (160L * 1024 * 1024)
#define ART_CPU_SECONDS 4
#define AID_NOBODY 9999

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS ART_MAX_DIM
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#include "stb_image.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

/* JPEG (FF D8 FF) or PNG (89 'P' 'N' 'G' 0D 0A 1A 0A) */
int art_magic_ok(const unsigned char *d, long n) {
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) return 1;
    static const unsigned char png[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    return n >= 8 && !memcmp(d, png, 8);
}

/* read at most max bytes; -1 if the file is bigger, unreadable or not a regular file */
long art_read_file(const char *path, unsigned char **out, long max) {
    *out = NULL;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > max) { close(fd); return -1; }
    unsigned char *buf = malloc((size_t)st.st_size);
    if (!buf) { close(fd); return -1; }
    long n = 0;
    while (n < st.st_size) {
        ssize_t r = read(fd, buf + n, (size_t)(st.st_size - n));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += r;
    }
    close(fd);
    if (n != st.st_size) { free(buf); return -1; }
    *out = buf;
    return n;
}

/* decode in this process (the child, or the off-car tests). Returns 0 and fills pal, or -1. */
int art_decode_buffer(const unsigned char *data, long len, const char *palette, const ArtOpts *o, ArtPalette *pal, char *why, int whylen) {
    memset(pal, 0, sizeof *pal);
    if (!art_magic_ok(data, len)) { snprintf(why, whylen, "not a JPEG or PNG"); return -1; }
    int w, h, comp;
    if (!stbi_info_from_memory(data, (int)len, &w, &h, &comp)) { snprintf(why, whylen, "unreadable header"); return -1; }
    if (w <= 0 || h <= 0 || w > ART_MAX_DIM || h > ART_MAX_DIM || (long long)w * h > ART_MAX_PIXELS) {
        snprintf(why, whylen, "too large (%dx%d)", w, h); return -1;
    }
    int want = (comp == 2 || comp == 4) ? 4 : 3;
    unsigned char *px = stbi_load_from_memory(data, (int)len, &w, &h, &comp, want);
    if (!px) { snprintf(why, whylen, "decode failed"); return -1; }
    const unsigned char *wr = KIA_R, *wg = KIA_G, *wb = KIA_B;
    if (palette && !strcmp(palette, "hyundai")) { wr = HYUNDAI_R; wg = HYUNDAI_G; wb = HYUNDAI_B; }
    unsigned char pale[64];
    for (int i = 0; i < 64; i++) { int m = wr[i] < wg[i] ? wr[i] : wg[i]; if (wb[i] < m) m = wb[i]; pale[i] = m > 150; }
    art_palette(px, w, h, want, wr, wg, wb, pale, o, pal);
    stbi_image_free(px);
    snprintf(why, whylen, "%dx%d", w, h);
    return 0;
}

static void limit(int res, rlim_t v) { struct rlimit rl = { v, v }; setrlimit(res, &rl); }

/* root -> nobody, for good; 0 if done or not root to begin with */
static int drop_root(void) {
    if (geteuid() != 0 && getuid() != 0) return 0;
    if (setgroups(0, NULL) || setgid(AID_NOBODY) || setuid(AID_NOBODY)) return -1;
    if (setuid(0) == 0 || geteuid() == 0 || getuid() == 0) return -1;   /* must not come back */
    return 0;
}

int art_decode_main(int argc, char **argv) {
    if (argc < 7) { fprintf(stderr, "usage: --art-decode <file> <kia|hyundai> <max_colors> <vivid> <skip_white>\n"); return 2; }
    ArtOpts o; art_default_opts(&o);
    o.max_colors = atoi(argv[4]); o.vivid = atoi(argv[5]); o.skip_white = atoi(argv[6]) ? 1 : 0;
    unsigned char *data;
    long n = art_read_file(argv[2], &data, ART_MAX_FILE);   /* read while we may still need root to */
    limit(RLIMIT_CPU, ART_CPU_SECONDS);
    limit(RLIMIT_FSIZE, 64 * 1024);     /* the answer is one short line (0 would also stop it going to a file) */
    limit(RLIMIT_CORE, 0);
#ifdef __linux__
    limit(RLIMIT_AS, ART_MEM_LIMIT);
#endif
    if (drop_root()) { printf("ERR cannot drop root\n"); return 1; }
    if (n < 0) { printf("ERR unreadable or larger than %d bytes\n", ART_MAX_FILE); return 1; }
    ArtPalette pal; char why[64], line[256];
    if (art_decode_buffer(data, n, argv[3], &o, &pal, why, sizeof why)) { printf("ERR %s\n", why); return 1; }
    art_format(&pal, line, sizeof line);
    printf("%s\n", line);
    fflush(stdout);
    return 0;
}
