/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Album artwork colours. A now-playing provider keeps the current cover as <art_dir>/art (JPEG or PNG, replaced
 * atomically by rename, removed when there is none) and, optionally, <art_dir>/info (title=, artist=, album=,
 * source= lines). With art_colors on, the music modes take their colours from it: Spectrum gives the bands the
 * cover's colours (the dominant one on the lowest bands, each on a share of the bands that follows its share of the
 * cover), Beat steps through them on each beat, Pulse pulses in the dominant one. Brightness and timing stay the
 * music's. No cover, or one with no usable colour (black, white, grey): the preset's own colours.
 * The file comes from the phone, so it is decoded by `ambientd --art-decode` in a child that holds nothing of the
 * daemon's but a pipe, has memory and CPU limits and drops root (artimg.c); its one-line answer is parsed strictly.
 * A decode that ran out of time, or was killed, is tried again later (2 s, 10 s, 30 s): within an album the cover
 * file doesn't change, so a slow decode once used to leave the rest of the album without its colours.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include "ambientd.h"

#define ART_POLL_MS 500
#ifndef ART_TIMEOUT_MS
#define ART_TIMEOUT_MS 5000
#endif
static const int RETRY_S[3] = { 2, 10, 30 };

ArtNow art;
char art_state_path[300];

static struct {
    int band_idx[MAXBANDS], bands_for;      /* Spectrum: each band's wheel colour, worked out for bands_for bands */
    long long seen, decoded, failed, pending;   /* file stamps: last poll, last decoded, last failed, being decoded */
    long long retry_stamp, retry_at; int retries;
    char key[48];                           /* the wheel and options the colours were worked out with */
    pid_t pid; int fd, len, exited, status; char buf[384];
    long long started, last_poll;
    char state[16], published[640];
    char was[16];                           /* the state from before album colours were turned off */
} A = { .bands_for = -1, .fd = -1 };

int art_active(void) {
    return C.art_colors && art.valid && art.pal.n > 0 && !gauge_mode() && !pulse_drive_colour();
}

static long long file_stamp(const char *path) {     /* 0: no usable file */
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) return 0;
#ifdef __APPLE__
    long long ns = (long long)st.st_mtimespec.tv_sec * 1000000000LL + st.st_mtimespec.tv_nsec;
#else
    long long ns = (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
#endif
    unsigned long long u = (unsigned long long)ns ^ ((unsigned long long)st.st_size << 20) ^ ((unsigned long long)st.st_ino << 40);
    long long h = (long long)(u & 0x7fffffffffffffffULL);
    return h ? h : 1;
}

/* art_state, for the app: what the colours come from now, and Auto's colours */
static void publish(const char *state) {
    if (g_dry) return;
    if (state != A.state) snprintf(A.state, sizeof A.state, "%s", state);
    char body[640], line[256] = "ART 0 0", autoc[160];
    if (!strcmp(state, "on") || !strcmp(state, "grey")) art_format(&art.pal, line, sizeof line);
    auto_colours_line(autoc, sizeof autoc);
    snprintf(body, sizeof body, "state=%s\npalette=%s\ninfo=%s\nauto=%s\n", state, line, strcmp(state, "on") ? "" : art.info, autoc);
    if (!strcmp(body, A.published)) return;
    if (!write_atomic(art_state_path, body, 0644, 0)) snprintf(A.published, sizeof A.published, "%s", body);
}

void art_publish_now(void) { publish(A.state[0] ? A.state : "none"); }

static void forget(const char *why, const char *state) {
    if (art.valid) say("artwork colours off: %s; the preset's own colours apply", why);
    art.valid = 0;
    A.bands_for = -1;
    publish(state);
}

void art_kill(void) {
    if (A.pid > 0) { kill(A.pid, SIGKILL); waitpid(A.pid, NULL, 0); A.pid = 0; }
    if (A.fd >= 0) { close(A.fd); A.fd = -1; }
    A.exited = 0;
}

int art_reaped(pid_t pid, int status) {
    if (pid != A.pid || pid <= 0) return 0;
    A.exited = 1; A.status = status; A.pid = 0;
    return 1;
}

static void read_info(void) {   /* "title" by artist (source), printable characters only */
    char path[200], line[256], title[96] = "", artist[96] = "", source[32] = "";
    snprintf(path, sizeof path, "%s/info", C.art_dir);
    art.info[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        for (char *c = line; *c; c++) if ((unsigned char)*c < 32 || *c == 127) *c = *c == '\n' ? 0 : ' ';
        if (!strncmp(line, "title=", 6)) snprintf(title, sizeof title, "%s", line + 6);
        else if (!strncmp(line, "artist=", 7)) snprintf(artist, sizeof artist, "%s", line + 7);
        else if (!strncmp(line, "source=", 7)) snprintf(source, sizeof source, "%s", line + 7);
    }
    fclose(f);
    if (source[0]) say("this cover came from %s", source);
    if (title[0] || artist[0])
        snprintf(art.info, sizeof art.info, "\"%s\" by %s%s%s%s", title, artist[0] ? artist : "?", source[0] ? " (" : "",
                 source, source[0] ? ")" : "");
}

static void use(const ArtPalette *p) {
    art.pal = *p;
    art.valid = p->n >= 1;
    A.bands_for = -1;
    for (int i = 0; i < p->n; i++) {        /* Beat's walk: the colours in wheel order (stable) */
        int j = i;
        for (; j > 0 && p->idx[art.order[j - 1]] > p->idx[i]; j--) art.order[j] = art.order[j - 1];
        art.order[j] = i;
    }
    art.pos = 0;
    read_info();
    char desc[200];
    art_describe(p, desc, sizeof desc);
    say("artwork%s%s: %s%s", art.info[0] ? " for " : "", art.info, desc, art.valid ? "" : "; the preset's own colours apply");
    publish(art.valid ? "on" : p->achromatic ? "grey" : "none");
}

static void start(const char *path, long long stamp) {
    int pfd[2];
    if (!self_exe[0] || pipe(pfd)) return;
    char maxc[8], vivid[8], skip[8];
    snprintf(maxc, sizeof maxc, "%d", C.art_max_colors);
    snprintf(vivid, sizeof vivid, "%d", C.art_vivid);
    snprintf(skip, sizeof skip, "%d", C.skip_white ? 1 : 0);
    char *argv[] = { self_exe, "--art-decode", (char *)path, active_palette, maxc, vivid, skip, NULL };
    char *envp[] = { NULL };
    A.exited = 0;
    pid_t p = fork();
    if (p == 0) {           /* nothing of the daemon's goes along: not the helper's pipes, the log or the sockets */
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0); dup2(pfd[1], 1); dup2(nul, 2);
        for (int fd = 3; fd < 1024; fd++) close(fd);
        execve(self_exe, argv, envp);
        _exit(127);
    }
    close(pfd[1]);
    if (p < 0) { close(pfd[0]); say("artwork: the decoder can't start: %s", strerror(errno)); return; }
    fcntl(pfd[0], F_SETFL, fcntl(pfd[0], F_GETFL) | O_NONBLOCK);
    fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    A.pid = p; A.fd = pfd[0]; A.len = 0; A.buf[0] = 0; A.started = now_ms(); A.pending = stamp;
}

/* the decoder didn't finish (too slow, or killed): try the same cover again a little later, three times at most */
static void retry_later(void) {
    if (A.retry_stamp != A.pending) { A.retry_stamp = A.pending; A.retries = 0; }
    if (A.retries < 3) {
        A.retry_at = now_ms() + RETRY_S[A.retries] * 1000LL;
        say("artwork: trying this cover again in %d s", RETRY_S[A.retries]);
        A.retries++;
    } else {
        A.retry_at = 0;
        say("artwork: this cover didn't decode in %d tries; it's left out until the next one", 4);
    }
}

static void collect(void) {
    if (A.fd < 0) return;
    reap();                 /* first: once it has exited, everything it wrote is in the pipe */
    for (;;) {
        if (A.len >= (int)sizeof A.buf - 1) break;
        ssize_t r = read(A.fd, A.buf + A.len, sizeof A.buf - 1 - A.len);
        if (r > 0) { A.len += (int)r; continue; }
        break;
    }
    A.buf[A.len] = 0;
    if (!A.exited) {
        if (now_ms() - A.started > ART_TIMEOUT_MS) {
            art_kill();
            A.failed = A.pending;
            say("artwork not used: the decoder took longer than %d ms", ART_TIMEOUT_MS);
            forget("the artwork decoder took too long", "failed");
            retry_later();
        }
        return;
    }
    close(A.fd); A.fd = -1; A.exited = 0;
    char *nl = strchr(A.buf, '\n');
    if (nl) *nl = 0;
    ArtPalette p;
    if (WIFEXITED(A.status) && WEXITSTATUS(A.status) == 0 && art_parse(A.buf, &p) == 0) {
        A.decoded = A.pending;
        if (A.retry_stamp == A.pending) A.retry_stamp = A.retry_at = 0;
        use(&p);
        return;
    }
    A.failed = A.pending;
    char why[96];
    if (!strncmp(A.buf, "ERR ", 4)) snprintf(why, sizeof why, "artwork not used: %.80s", A.buf + 4);
    else if (WIFSIGNALED(A.status)) snprintf(why, sizeof why, "the artwork decoder stopped (signal %d)", WTERMSIG(A.status));
    else snprintf(why, sizeof why, "the artwork decoder failed");
    say("%s", why);
    forget(why, "failed");
    if (WIFSIGNALED(A.status)) retry_later();     /* killed, not a verdict on the cover */
    else if (A.retry_stamp == A.pending) A.retry_at = 0;
}

/* every ART_POLL_MS: a new cover (held still for one poll) is decoded; a removed one turns the colours off */
void art_poll(void) {
    if (A.pid > 0 || A.fd >= 0) collect();
    long long now = now_ms();
    if (now - A.last_poll < ART_POLL_MS && now >= A.last_poll) return;
    A.last_poll = now;
    if (!C.art_colors) {
        if (A.pid > 0 || A.fd >= 0) art_kill();
        if (strcmp(A.state, "off")) snprintf(A.was, sizeof A.was, "%s", A.state);
        publish("off");
        return;
    }
    char path[200], key[48];
    snprintf(path, sizeof path, "%s/art", C.art_dir);
    if (!strcmp(A.state, "off")) {  /* on again, back from Christmas or an effect: a cover read before isn't read twice */
        long long same = file_stamp(path);
        publish(A.was[0] && same && (same == A.decoded || same == A.failed) ? A.was : "none");
    }
    publish(A.state[0] ? A.state : "none");     /* Auto's colours as they are now (written only when changed) */
    snprintf(key, sizeof key, "%s %d %d %d", active_palette, C.art_max_colors, C.art_vivid, C.skip_white ? 1 : 0);
    if (strcmp(key, A.key)) {
        snprintf(A.key, sizeof A.key, "%s", key);
        A.decoded = A.failed = A.retry_stamp = A.retry_at = 0;
    }
    long long s = file_stamp(path);
    if (!s) {
        if (A.seen || art.valid) forget("no artwork for this track", "none");
        else publish("none");
        A.seen = A.decoded = 0;
        return;
    }
    if (s != A.seen) { A.seen = s; return; }   /* changed since the last look: let it settle */
    if (A.pid > 0 || A.fd >= 0 || s == A.decoded) return;
    if (s == A.failed) {
        if (s != A.retry_stamp || !A.retry_at || now < A.retry_at) return;
        A.retry_at = 0;
    }
    start(path, s);
}

/* the analysis tools: decode one cover now, through the same child */
int art_decode_now(const char *path) {
    start(path, 1);
    while (A.pid > 0 || A.fd >= 0) { sleep_ms(5); collect(); }
    return art.valid ? 0 : -1;
}

int art_band_colour(int band) {
    if (A.bands_for != C.nbands) { art_assign_bands(&art.pal, C.nbands, A.band_idx); A.bands_for = C.nbands; }
    return band >= 0 && band < C.nbands ? A.band_idx[band] : -1;
}
