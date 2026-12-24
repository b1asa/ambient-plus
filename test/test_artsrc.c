/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host test for the service's side of album artwork (src/art.c): watching <art_dir>/art, the decoder child (the host
 * build of ambientd, or stand-in scripts), track changes, failures, timeouts and their retries, and what the child
 * inherits. art.c is compiled into the test (for its private state); the other modules are linked as they are.
 *   build/test_artsrc build/ambientd-host      (./build.sh test builds and runs it)
 */
#define ART_TIMEOUT_MS 400
#include "../src/art.c"

#include <stdlib.h>

/* never assert(): it compiles away under NDEBUG, and with it whatever it was doing */
static void must(int ok, const char *what) { if (!ok) { printf("setup failed: %s (%s)\n", what, strerror(errno)); exit(2); } }

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char dir[256], real_exe[256];

static void put(const char *src) {     /* as a provider does: write beside, then rename over */
    char tmp[300], dst[300], cmd[700];
    snprintf(tmp, sizeof tmp, "%s/art.tmp", dir); snprintf(dst, sizeof dst, "%s/art", dir);
    snprintf(cmd, sizeof cmd, "cp '%s' '%s'", src, tmp); must(!system(cmd), cmd);
    must(!rename(tmp, dst), "rename");
}
static int busy(void) { return A.pid > 0 || A.fd >= 0; }
static void tick(void) { A.last_poll = 0; art_poll(); }
static void finish(void) { for (int i = 0; i < 400 && busy(); i++) { usleep(5000); art_poll(); } }
static void settle(void) { tick(); tick(); finish(); }  /* a change is decoded once it held still for a poll */
static void script(const char *path, const char *body) {
    FILE *f = fopen(path, "w"); must(f != NULL, path); fprintf(f, "#!/bin/sh\n%s\n", body); fclose(f); chmod(path, 0755);
}
static void state(char *st, int len) {
    st[0] = 0;
    FILE *f = fopen(art_state_path, "r");
    if (f) { size_t k = fread(st, 1, len - 1, f); st[k] = 0; fclose(f); }
}
static void use_decoder(const char *path) { snprintf(self_exe, sizeof self_exe, "%s", path); }

int main(int argc, char **argv) {
    if (argc < 2 || !realpath(argv[1], real_exe)) { fprintf(stderr, "usage: test_artsrc <host ambientd>\n"); return 2; }
    snprintf(dir, sizeof dir, "%s/ap-artsrc-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    must(mkdtemp(dir) != NULL, "mkdtemp");
    paths_default();
    settings_load("/nonexistent");
    snprintf(C.art_dir, sizeof C.art_dir, "%s", dir);
    use_decoder(real_exe);
    snprintf(art_state_path, sizeof art_state_path, "%s/art_state", dir);
    snprintf(C.mode, sizeof C.mode, "spectrum");
    char st[700];

    /* off: nothing is decoded */
    C.art_colors = 0; put("test/art/two.png"); settle();
    CHECK(!art.valid && A.pid == 0, "art_colors=0 decoded anyway");

    /* on: the cover's colours */
    C.art_colors = 1; settle();
    CHECK(art.valid && art.pal.n == 2 && art_active(), "two.png: valid=%d n=%d", art.valid, art.pal.n);
    int first = art.pal.idx[0];
    state(st, sizeof st);
    char want[80]; snprintf(want, sizeof want, "state=on\npalette=ART 2 0 %d:", first);
    CHECK(!strncmp(st, want, strlen(want)), "art_state for the app: %s", st);
    CHECK(art_band_colour(0) == first, "lowest band should have the dominant colour");
    CHECK(strstr(st, "\nauto=\n") != NULL, "auto= should be empty outside Auto: %s", st);

    /* Auto: every colour it uses goes to the app, the cover's first. two.png's two get two neighbours: 4 colours */
    snprintf(C.mode, sizeof C.mode, "auto"); art_publish_now();
    state(st, sizeof st);
    const char *al = strstr(st, "\nauto=");
    int given = -1, c0 = -1, nc = 0;
    if (al) { sscanf(al, "\nauto=%d %d:", &given, &c0); for (const char *q = al + 1; *q && *q != '\n'; q++) nc += *q == ':'; }
    CHECK(given == 2 && c0 == first && nc == 4, "Auto's colours for the app: given %d, first #%d, %d colours: %s", given, c0, nc, st);
    /* a black-and-white cover: white (#35 on the Kia wheel) first, the only one of its own, and two that go with it */
    put("test/art/mono.jpg"); settle();
    state(st, sizeof st);
    CHECK(art.valid && art.pal.n == 3 && art.pal.achromatic && art.pal.idx[0] == 35, "mono.jpg: valid %d n %d #%d", art.valid, art.pal.n, art.pal.idx[0]);
    CHECK(!strncmp(st, "state=on\npalette=ART 3 1 35:600:", 32) && strstr(st, "\nauto=1 35:600 "), "art_state for a black-and-white cover: %s", st);
    snprintf(C.mode, sizeof C.mode, "spectrum"); art_publish_now();
    put("test/art/two.png"); settle();

    /* off and on again (Christmas and back) while the song plays: the same cover, at once, and not read a second time */
    char was[700]; state(was, sizeof was);
    long long read_once = A.decoded;
    C.art_colors = 0; tick(); tick();
    state(st, sizeof st);
    CHECK(!strncmp(st, "state=off\n", 10) && !art_active(), "album colours off: %s", st);
    C.art_colors = 1; tick();
    state(st, sizeof st);
    CHECK(!strcmp(st, was) && art_active() && A.pid == 0 && A.decoded == read_once, "on again, the cover is lost: %s", st);
    /* the song changed meanwhile: the old cover's colours aren't passed off as the new one's, which is read */
    C.art_colors = 0; tick(); put("test/art/photo.jpg"); tick();
    C.art_colors = 1; tick();
    state(st, sizeof st);
    CHECK(strncmp(st, "state=on\n", 9), "on again with another cover, before it's read: %s", st);
    settle(); state(st, sizeof st);
    CHECK(!strncmp(st, "state=on\n", 9) && strcmp(st, was), "on again with another cover: %s", st);
    /* and removed meanwhile */
    C.art_colors = 0; tick(); { char q[300]; snprintf(q, sizeof q, "%s/art", dir); unlink(q); }
    C.art_colors = 1; tick(); state(st, sizeof st);
    CHECK(!strncmp(st, "state=none\n", 11) && !art_active(), "on again with no cover: %s", st);
    put("test/art/two.png"); settle();

    /* a change is only decoded once it holds still for a poll */
    put("test/art/sunset.jpg"); tick();
    CHECK(A.pid == 0 && art.pal.n == 2, "decoded before the file held still");
    tick(); finish();
    CHECK(art.valid && art.pal.n >= 3, "sunset.jpg: n=%d", art.pal.n);

    /* the same file isn't decoded again */
    long long d = A.decoded; tick(); tick();
    CHECK(A.pid == 0 && A.decoded == d, "decoded the same cover twice");

    /* a setting that changes the colours decodes it again */
    C.art_max_colors = 2; settle();
    CHECK(art.valid && art.pal.n == 2, "art_max_colors=2 not applied: n=%d", art.pal.n);
    C.art_max_colors = 5;

    /* a cover the decoder rejects as broken: back to the preset's colours, and it isn't tried again */
    put("test/art/bad/truncated.jpg"); settle();
    CHECK(!art.valid && !art_active() && A.failed == A.seen, "truncated: valid=%d", art.valid);
    state(st, sizeof st);
    CHECK(!strcmp(st, "state=failed\npalette=ART 0 0\ninfo=\nauto=\n"), "art_state after a broken cover: %s", st);
    CHECK(A.retry_at == 0, "a broken cover was set to be tried again");
    A.retry_at = 1; tick(); tick();         /* even with a retry time that has passed: not the broken cover */
    CHECK(A.pid == 0, "tried a broken cover again");
    A.retry_at = 0;

    /* a good one again, then none (the provider removed it at a track with no artwork) */
    put("test/art/photo.jpg"); settle();
    CHECK(art.valid, "photo.jpg after a broken cover");
    char p[300]; snprintf(p, sizeof p, "%s/art", dir); unlink(p);
    tick();
    CHECK(!art.valid && !art_active(), "removed cover still in use");

    /* the info file is read for the log, control characters dropped */
    char ip[300]; snprintf(ip, sizeof ip, "%s/info", dir);
    FILE *f = fopen(ip, "w"); must(f != NULL, ip); fprintf(f, "title=Song\x1b[2J One\nartist=Some Band\nsource=carplay\n"); fclose(f);
    put("test/art/two.png"); settle();
    CHECK(strstr(art.info, "\"Song [2J One\" by Some Band (carplay)") != NULL, "info: %s", art.info);

    /* a symlink is not followed (the provider writes regular files) */
    unlink(p); must(!symlink("/etc/passwd", p), "symlink"); tick(); tick();
    CHECK(!art.valid && A.pid == 0, "followed a symlink");
    unlink(p);

    /* a decoder that hangs is killed after ART_TIMEOUT_MS */
    char slow[300]; snprintf(slow, sizeof slow, "%s/slow.sh", dir);
    script(slow, "sleep 30; echo 'ART 0 1'");
    use_decoder(slow);
    put("test/art/two.png"); tick(); tick();
    pid_t child = A.pid;
    CHECK(child > 0, "slow decoder not started");
    long long t0 = now_ms();
    while (busy() && now_ms() - t0 < 3000) { usleep(10000); art_poll(); }
    CHECK(A.pid == 0 && A.fd < 0 && !art.valid, "slow decoder not stopped");
    CHECK(child > 0 && kill(child, 0) != 0, "slow decoder still alive");
    CHECK(now_ms() - t0 < 1500, "timeout took %lld ms", now_ms() - t0);

    /* ... and the same cover is tried again: after 2 s, then 10 s, then 30 s, then left until the next cover (the
       album art bug: within an album the cover file doesn't change, so one slow decode left the album without its
       colours) */
    static const int wait_s[3] = { 2, 10, 30 };
    for (int k = 0; k < 3; k++) {
        long long due = A.retry_at - now_ms();
        CHECK(A.retry_at > 0 && due > wait_s[k] * 1000 - 500 && due <= wait_s[k] * 1000,
              "retry %d: due in %lld ms, not %d s", k + 1, due, wait_s[k]);
        tick(); tick();
        CHECK(A.pid == 0, "retry %d: started before its time", k + 1);
        A.retry_at = now_ms() - 1;          /* the wait is over */
        tick();
        CHECK(A.pid > 0, "retry %d: the cover wasn't tried again", k + 1);
        t0 = now_ms();
        while (busy() && now_ms() - t0 < 3000) { usleep(10000); art_poll(); }
    }
    CHECK(A.retry_at == 0, "a fourth try was set after three retries");
    tick(); tick();
    CHECK(A.pid == 0, "tried a fourth time");
    /* a retry that succeeds: the real decoder is back, and a slow first try is followed by a good second one */
    put("test/art/sunset.jpg"); tick(); tick();
    t0 = now_ms();
    while (busy() && now_ms() - t0 < 3000) { usleep(10000); art_poll(); }
    CHECK(!art.valid && A.retry_at > 0, "the next cover's slow decode: no retry set");
    use_decoder(real_exe);
    A.retry_at = now_ms() - 1;
    tick(); finish();
    CHECK(art.valid && art.pal.n >= 3 && A.retry_at == 0, "the retried cover's colours: valid %d n %d", art.valid, art.pal.n);
    /* a decoder killed from outside (not a verdict on the cover) is tried again too */
    char killed[300]; snprintf(killed, sizeof killed, "%s/killed.sh", dir);
    script(killed, "kill -KILL $$");
    use_decoder(killed);
    put("test/art/two.png"); settle();
    CHECK(!art.valid && A.retry_at > 0, "a killed decoder: no retry set");
    use_decoder(real_exe);
    A.retry_at = now_ms() - 1;
    tick(); finish();
    CHECK(art.valid && art.pal.n == 2, "two.png after a killed decoder: valid %d n %d", art.valid, art.pal.n);

    /* a decoder that lies is not believed */
    char liar[300]; snprintf(liar, sizeof liar, "%s/liar.sh", dir);
    script(liar, "echo 'ART 2 0 70:500:ffffff 3:500:000000'");
    use_decoder(liar);
    put("test/art/sunset.jpg"); settle();
    CHECK(!art.valid, "accepted an out-of-range wheel index");
    script(liar, "kill -SEGV $$");
    put("test/art/photo.jpg"); settle();
    CHECK(!art.valid, "accepted a crashed decoder");
    A.retry_at = 0;

    /* the child gets stdin, stdout and stderr only: none of the service's descriptors (helper pipe, log, sockets) */
    int leak = 50;                                         /* not close-on-exec, as the service's are; a number the */
    must(dup2(open("/dev/null", O_RDONLY), leak) == leak, "dup2");  /* shell and ls won't use for themselves */
    char fds[300], spy[300], body[700];
    snprintf(fds, sizeof fds, "%s/fds", dir); snprintf(spy, sizeof spy, "%s/spy.sh", dir);
    snprintf(body, sizeof body, "ls /dev/fd > '%s'; env | wc -l | tr -d ' ' >> '%s'; echo 'ART 0 1'", fds, fds);
    script(spy, body);
    use_decoder(spy);
    put("test/art/two.png"); settle();
    f = fopen(fds, "r"); char line[64]; int seen_leak = 0, n = 0;
    while (f && fgets(line, sizeof line, f)) { if (atoi(line) == leak) seen_leak = 1; n++; }
    if (f) fclose(f);
    CHECK(n > 0, "spy decoder did not run");
    CHECK(!seen_leak, "the decoder child inherited descriptor %d", leak);
    close(leak);

    if (geteuid() == 0)     /* the real decoder drops root when it has it (only checkable as root) */
        printf("  (root: run %s --art-decode test/art/two.png kia 5 50 1 && id -u by hand to see the uid)\n", real_exe);

    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd)) printf("  (couldn't remove %s)\n", dir);
    printf("artwork source tests: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
