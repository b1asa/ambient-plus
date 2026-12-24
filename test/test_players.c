/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host test for src/players.c: when the players' helper runs, how it ends, what reaches the log, and that one which
 * keeps ending is left alone. The helper is a stand-in script (app_process); players.c is compiled in for its private
 * state, the other modules are linked as they are.
 *   build/test_players      (./build.sh test builds and runs it)
 */
#include "../src/players.c"

#include <stdlib.h>
#include <sys/stat.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } } while (0)
static void must(int ok, const char *what) { if (!ok) { fprintf(stderr, "setup failed: %s (%s)\n", what, strerror(errno)); exit(2); } }

static char T[200], LOG[300];
static void put(const char *name, const char *body, int mode) {
    char p[400];
    snprintf(p, sizeof p, "%s/%s", T, name);
    FILE *f = fopen(p, "w");
    must(f != NULL, p);
    fputs(body, f);
    fclose(f);
    chmod(p, mode);
}
static int has(const char *name, const char *text) {
    char p[400], b[8192];
    snprintf(p, sizeof p, "%s/%s", T, name);
    fflush(stdout);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    return strstr(b, text) != NULL;
}
static void run(int ms) { for (int i = 0; i < ms; i += 10) { reap(); players_tick(); usleep(10000); } }
static void look(void) { H.looked = now_ms() - LOOK_MS; }

/* works until its stdin closes, then says so */
#define WORKS "#!/bin/sh\nd=$(dirname \"$0\")\necho \"$* CLASSPATH=$CLASSPATH ANDROID_DATA=$ANDROID_DATA\" >> \"$d/args\"\n" \
              "echo 'listening'\nprintf 'odd\\033[2J line\\n'\nwhile read -r l; do :; done\necho ended >> \"$d/ended\"\n"

int main(void) {
    snprintf(T, sizeof T, "/tmp/ap-players-XXXXXX");
    must(mkdtemp(T) != NULL, "mkdtemp");
    snprintf(LOG, sizeof LOG, "%s/log", T);
    must(freopen(LOG, "w", stdout) != NULL, LOG);
    signal(SIGPIPE, SIG_IGN);
    paths_default();
    settings_load("/nonexistent");
    snprintf(P.app_process, sizeof P.app_process, "%s/app_process", T);
    snprintf(P.apk, sizeof P.apk, "%s/app.apk", T);
    snprintf(P.state, sizeof P.state, "%s/state", T);
    snprintf(P.hmgapi, sizeof P.hmgapi, "%s", T);
    put("app.apk", "x", 0644);
    put("app_process", WORKS, 0755);
    char s[300];
    snprintf(s, sizeof s, "%s/settings", T);
    must(!mkdir(s, 0755), s);
    C.enabled = 1;

    /* off until the owner turns it on: no settings file, one without the setting, one with something else in it */
    snprintf(C.mode, sizeof C.mode, "auto"); C.art_colors = 1; run(100);
    CHECK(H.pid == 0 && !has("args", "PlayerArt"), "started without the owner turning it on");
    put("settings/ambient-plus.json", "{\"carplay_art\": true}\n", 0644); look(); run(100);
    CHECK(H.pid == 0, "another setting turned it on");
    put("settings/ambient-plus.json", "{\"players_art\": null}\n", 0644); look(); run(100);
    CHECK(H.pid == 0, "something other than true turned it on");
    put("settings/ambient-plus.json", "{\"players_art\": true}\n", 0644); look();

    snprintf(C.mode, sizeof C.mode, "auto"); C.art_colors = 0; run(50);
    CHECK(H.pid == 0, "started without album art in use");
    C.art_colors = 1; snprintf(C.mode, sizeof C.mode, "speed"); run(50);
    CHECK(H.pid == 0, "started in a driving mode");
    snprintf(C.mode, sizeof C.mode, "auto"); C.enabled = 0; run(50);
    CHECK(H.pid == 0, "started while switched off");
    C.enabled = 1; run(400);
    pid_t p = H.pid;
    CHECK(p > 0 && kill(p, 0) == 0, "not running in a music mode with album art");
    char want[400];
    snprintf(want, sizeof want, "/system/bin ambientplus.app.PlayerArt CLASSPATH=%s ANDROID_DATA=%s\n", P.apk, P.state);
    CHECK(has("args", want), "started with other arguments than app_process needs");
    CHECK(has("log", "players' album art: listening"), "its lines aren't in the log");
    CHECK(has("log", "odd [2J line"), "control characters reached the log");
    run(100);
    CHECK(H.pid == p, "started twice");

    snprintf(C.mode, sizeof C.mode, "rainbow"); run(400);
    CHECK(H.pid == 0 && has("ended", "ended"), "an effect: it should end by itself, its cover taken back");
    CHECK(H.ended == 0 && H.wr < 0 && H.rd < 0, "an end that was asked for counted as a failure, or left a pipe open");
    snprintf(C.mode, sizeof C.mode, "auto"); run(300);
    CHECK(H.pid > 0, "music again: not started again");

    put("settings/ambient-plus.json", "{\"carplay_art\": false, \"players_art\": true}\n", 0644); look(); run(200);
    CHECK(H.pid > 0 && !H.ending, "another setting switched it off");
    put("settings/ambient-plus.json", "{\n  \"players_art\" : false\n}\n", 0644); look(); run(400);
    CHECK(H.pid == 0, "the owner's setting didn't stop it");
    put("settings/ambient-plus.json", "{\"players_art\":true}\n", 0644); look(); run(300);
    CHECK(H.pid > 0, "the owner's setting didn't start it");

    /* one that ignores the end of its stdin is killed */
    put("app_process", "#!/bin/sh\nexec sleep 60\n", 0755);
    p = H.pid;
    players_stop(); run(500);
    CHECK(H.pid != p, "the last one is still there");
    p = H.pid;
    CHECK(p > 0, "stand-in not started");
    snprintf(C.mode, sizeof C.mode, "solid"); run(100);
    CHECK(H.pid == p && H.ending, "not told to end");
    H.ending -= END_MS + 1; run(200);
    CHECK(H.pid == 0 && kill(p, 0) != 0, "one that wouldn't end is still there");

    /* one that keeps ending: a minute between tries, TRIES in all */
    snprintf(C.mode, sizeof C.mode, "auto");
    put("app_process", "#!/bin/sh\necho no\nexit 3\n", 0755); run(300);
    CHECK(H.pid == 0 && H.ended == 1 && H.again > now_ms() + 50000, "started again at once: %d ends", H.ended);
    CHECK(has("log", "players' album art: no"), "its last words aren't in the log");
    for (int i = 0; i < 10; i++) { H.again = 0; run(150); }
    CHECK(H.ended == TRIES && H.pid == 0, "%d tries, not %d", H.ended, TRIES);
    CHECK(has("log", "keeps ending"), "giving up isn't in the log");

    /* no app_process here (the Mac): quietly none */
    memset(&H, 0, sizeof H); H.wr = H.rd = -1;
    snprintf(P.app_process, sizeof P.app_process, "%s/none", T); run(100);
    CHECK(H.pid == 0 && H.ended == TRIES, "tried again without an app_process");

    char cmd[300];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", T);
    if (fails) fprintf(stderr, "(log: %s)\n", LOG);
    else must(!system(cmd), cmd);
    fprintf(stderr, "players' helper tests: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
