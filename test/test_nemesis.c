/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host test of what the service does for itself on NEMESIS (src/nemesis.c and P.nemesis elsewhere): the guard at start,
 * the light given back within the 0.2 s NEMESIS leaves after its stop signal, and after no time at all, the car's
 * readings through the helper, a nearly full /data, the covers' helper, and the app's settings over an update. The whole
 * service runs in processes of its own; test/nemesis_standin.py plays the head unit's programs. No car, no NEMESIS.
 *   build/test_nemesis test/nemesis_standin.py [part]      (./build.sh test builds and runs it)
 */
#include "../src/nemesis.c"
#include <signal.h>
#include <sys/wait.h>
#define main service_main
#include "../src/main.c"
#undef main

static FILE *rep;
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(rep, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(rep, __VA_ARGS__); fprintf(rep, "\n"); } } while (0)
static void must(int ok, const char *what) { if (!ok) { fprintf(rep, "setup failed: %s (%s)\n", what, strerror(errno)); exit(2); } }

static char T[200];
static const char *at(const char *name) {
    static char p[4][400];
    static int k;
    k = (k + 1) % 4;
    snprintf(p[k], sizeof p[k], "%s/%s", T, name);
    return p[k];
}
static void put(const char *name, const char *text) {
    mkdir_for(at(name));
    FILE *f = fopen(at(name), "w");
    must(f != NULL, name);
    fputs(text, f);
    fclose(f);
}
static const char *text_of(const char *name) {
    static char b[4][65536];
    static int k;
    k = (k + 1) % 4;
    FILE *f = fopen(at(name), "r");
    size_t n = f ? fread(b[k], 1, sizeof b[k] - 1, f) : 0;
    if (f) fclose(f);
    b[k][n] = 0;
    return b[k];
}
static int there(const char *name) { struct stat st; return !lstat(at(name), &st); }
static int has(const char *name, const char *text) { return strstr(text_of(name), text) != NULL; }
static int mode_of(const char *name) { struct stat st; return stat(at(name), &st) ? -1 : (int)(st.st_mode & 0777); }
static int count(const char *name, const char *text) {
    int n = 0;
    for (const char *p = text_of(name); (p = strstr(p, text)); p += strlen(text)) n++;
    return n;
}
#define UNTIL(c, ms) ({ long long e_ = now_ms() + (ms); int ok_; while (!(ok_ = !!(c)) && now_ms() < e_) usleep(5000); ok_; })

#define OWNER "70 40 220 5 1 1\n"       /* r g b level drive dim, as the lamp's file has it: no colour of Ambient+'s */

static char settings_dir[300];

/* everything as after an install, the lamp showing the owner's light */
static void fresh(const char *mode) {
    char cmd[400];
    snprintf(cmd, sizeof cmd, "rm -rf '%s/state' '%s/lamp' '%s/settings' '%s/hmgapi' '%s/started'", T, T, T, T, T);
    must(!system(cmd), cmd);
    put("lamp/state", OWNER);
    put("lamp/log", "");
    put("car.txt", "speed 43.20\ngear.park 1\n");
    put("boot_id", "boot-1\n");
    put("settings/mode", mode);
    put("started", "");
    guard_since = room_at = -1;
    data_room = 1;
}

static pid_t start(void) {
    fflush(NULL);
    pid_t p = fork();
    if (p) return p;
    alarm(60);
    _exit(service(settings_dir, NULL));
}

static int gone_by(pid_t p, int ms) { return UNTIL(waitpid(p, NULL, WNOHANG) == p, ms); }
static void finish(pid_t p) { kill(p, SIGTERM); if (!gone_by(p, 5000)) { kill(p, SIGKILL); waitpid(p, NULL, 0); } }

int main(int argc, char **argv) {
    rep = fdopen(dup(1), "w");
    setvbuf(rep, NULL, _IOLBF, 0);
    must(argc > 1, "usage: test_nemesis test/nemesis_standin.py [part]");
    if (argc == 2) {        /* all of them, side by side: mostly waiting, over half a minute one after another */
        static const char *const all[] = { "guard", "rest", "stop", "kill", "loopback", "other", "readings", "power", "covers", "nocovers", "full", "settings", "report" };
        int n = (int)(sizeof all / sizeof all[0]), bad = 0, one;
        for (int i = 0; i < n; i++) if (!fork()) { execl(argv[0], argv[0], argv[1], all[i], (char *)NULL); _exit(127); }
        while (wait(&one) > 0) bad += one != 0;
        fprintf(rep, bad ? "test_nemesis: %d of %d parts FAILED\n" : "test_nemesis: all %2$d parts passed\n", bad, n);
        return bad > 0;
    }
    const char *part = argv[2];
    snprintf(T, sizeof T, "/tmp/ap-nemesis-XXXXXX");
    must(mkdtemp(T) != NULL, "mkdtemp");
    must(freopen(at("out"), "a", stdout) != NULL, "out");
    setenv("AP_T", T, 1);
    signal(SIGPIPE, SIG_IGN);
    char standin[1000];
    must(realpath(argv[1], standin) != NULL, argv[1]);
    paths_default();
    P.nemesis = 1;
    static const char *const names[] = { "app_process", "service", "logcat", "nemesis" };
    char *to[] = { P.app_process, P.service, P.logcat, P.nemesis_tool };
    mkdir(at("bin"), 0755);
    for (int i = 0; i < 4; i++) {
        char p[300];
        snprintf(p, sizeof p, "bin/%s", names[i]);
        must(!symlink(standin, at(p)), p);
        snprintf(to[i], sizeof P.service, "%s", at(p));
    }
    put("app.apk", "x");
    snprintf(P.apk, sizeof P.apk, "%s", at("app.apk"));
    snprintf(P.state, sizeof P.state, "%s", at("state"));
    snprintf(P.pub, sizeof P.pub, "%s", at("state/public"));
    snprintf(P.hmgapi, sizeof P.hmgapi, "%s", at("hmgapi"));
    snprintf(P.packages, sizeof P.packages, "%s", at("packages"));
    snprintf(P.boot_id, sizeof P.boot_id, "%s", at("boot_id"));
    snprintf(P.build_prop, sizeof P.build_prop, "%s", at("build.prop"));
    snprintf(P.meter, sizeof P.meter, "%s", at("meter"));
    snprintf(settings_dir, sizeof settings_dir, "%s", at("settings"));
    put("build.prop", "ro.build.product=CVEV.USA.S5W_M.V009.001.260507\n");
    for (int i = 0; i < 3; i++) P.usb[i][0] = 0;
    P.read_wait_ms = 20;
    P.boot_retry_ms = 1;

    pid_t p;
    long long t0;
    int st = -1;
    char b[128], cmd[400], app_dir_[300];

    /* ---------- the guard: boots are counted, not starts ---------- */
    if (!strcmp(part, "guard")) {
    fresh("rainbow\n");
    CHECK(guard_start() == 0 && has("state/starts", "boot-1 1"), "first start: %s", text_of("state/starts"));
    CHECK(guard_start() == 0 && has("state/starts", "boot-1 1"), "a second start in one boot counted: %s", text_of("state/starts"));
    put("boot_id", "boot-2\n"); CHECK(guard_start() == 0, "second boot");
    put("boot_id", "boot-3\n"); CHECK(guard_start() == 0, "third boot");
    put("boot_id", "boot-4\n"); CHECK(guard_start() == 1, "fourth boot after three cut short: should rest");
    CHECK(guard_start() == 1, "a restart by NEMESIS in that boot: should still rest");
    guard_clear();
    CHECK(!there("state/starts") && guard_start() == 0, "cleared: should start");
    P.well_ms = 0; guard_tick(); P.well_ms = 90000;
    CHECK(!there("state/starts"), "running well didn't clear the count");
    put("state/starts", "x"); CHECK(guard_start() == 0 && has("state/starts", "boot-4 1"), "a damaged count: %s", text_of("state/starts"));
    unlink(at("state/starts"));
    must(!mkdir(at("state/starts"), 0755), "state/starts");
    CHECK(guard_start() == -1, "a count that can't be written went unnoticed");
    rmdir(at("state/starts"));
    P.nemesis = 0;
    CHECK(guard_start() == 0 && !there("state/starts"), "HMG-API's build counts starts too");
    P.nemesis = 1;
    }

    /* ---------- resting: nothing is started, sent or opened until it's switched off and on ---------- */
    if (!strcmp(part, "rest")) {
    fresh("rainbow\n");
    put("state/starts", "boot-0 3\n");
    p = start();
    CHECK(UNTIL(there("state/public/resting"), 3000), "resting, and the app isn't told");
    usleep(300000);
    CHECK(has("state/public/resting", "restarts") && !strcmp(text_of("started"), "") && !strcmp(text_of("lamp/state"), OWNER) && !there("meter"),
          "while resting: started \"%s\", lamp %s", text_of("started"), text_of("lamp/state"));
    put("settings/enabled", "0\n"); usleep(1200000);
    CHECK(there("state/public/resting") && !strcmp(text_of("started"), ""), "switched off: it started");
    put("settings/enabled", "1\n");
    CHECK(UNTIL(strcmp(text_of("lamp/state"), OWNER) && !there("state/public/resting"), 5000), "switched on again: it didn't start");
    CHECK(has("state/starts", "boot-1 1"), "after resting, the count: %s", text_of("state/starts"));
    finish(p);
    }

    /* ---------- stopped by NEMESIS: a signal to this process only, killed 0.2 s later ---------- */
    if (!strcmp(part, "stop")) {
    int worst = 0;
    for (int i = 0; i < 5; i++) {
        static const char *const modes[] = { "solid\n", "rainbow\n", "speed\n", "breathe\n", "speed\n" };
        fresh(modes[i]);
        p = start();
        CHECK(UNTIL(strcmp(text_of("lamp/state"), OWNER) && has("state/user_light", " 1 1\n"), 5000), "the light isn't on: %s", text_of("lamp/state"));
        usleep(400000 + i * 37000);
        t0 = now_ms();
        kill(p, SIGTERM);
        int back = UNTIL(!strcmp(text_of("lamp/state"), OWNER), 200), ms = (int)(now_ms() - t0);
        if (ms > worst) worst = ms;
        long left = 200 - (long)(now_ms() - t0);
        if (left > 0) usleep(left * 1000);
        kill(p, SIGKILL);
        waitpid(p, NULL, 0);
        CHECK(back, "the owner's light wasn't back 200 ms after the stop signal: %s", text_of("lamp/state"));
        CHECK(!there("state/starts"), "a stop that was asked for counts as cut short");
        CHECK(!has("started", "service call com.hkmc.micom.system"), "the slow way was used: %s", text_of("started"));
    }
    fprintf(rep, "stop: the owner's light was back at most %d ms after the stop signal (5 stops, stand-in lamp on this Mac; NEMESIS waits 200)\n", worst);
    }

    /* ---------- killed outright, then --give-back, as before an update ---------- */
    if (!strcmp(part, "kill")) {
    fresh("solid\n");
    p = start();
    CHECK(UNTIL(strcmp(text_of("lamp/state"), OWNER) && has("state/user_light", " 1 1\n"), 5000), "the light isn't on");
    usleep(300000);
    kill(p, SIGKILL); waitpid(p, NULL, 0);
    CHECK(strcmp(text_of("lamp/state"), OWNER), "killed, and the light is back by itself?");
    CHECK(UNTIL(count("started", "ended ambientplus.app.LampBridge") == 1, 3000), "the helper outlived the service");
    fflush(NULL);
    if (!(p = fork())) _exit(give_back());
    waitpid(p, &st, 0);
    CHECK(st == 0 && !strcmp(text_of("lamp/state"), OWNER), "--give-back: status %d, lamp %s", st, text_of("lamp/state"));
    CHECK(!there("state/original_light") && !there("state/starts"), "--give-back left its own files");
    put("lamp/state", "1 2 3 4 1 1\n");     /* the owner picks another light, and the package goes */
    fflush(NULL);
    if (!(p = fork())) _exit(give_back());
    waitpid(p, &st, 0);
    CHECK(!strcmp(text_of("lamp/state"), "1 2 3 4 1 1\n"), "--give-back with nothing to give back changed the lamp: %s", text_of("lamp/state"));
    }

    /* ---------- no loopback switch (this build has none): the service stays, the other modes work ---------- */
    if (!strcmp(part, "loopback")) {
    fresh("beat\n");
    p = start();
    CHECK(!gone_by(p, 1500), "without a loopback switch the service ends");
    CHECK(count("state/ambientd.log", "loopback can't be switched on") == 1 || count("out", "loopback can't be switched on") >= 1, "it isn't said");
    put("settings/mode", "solid\n");
    CHECK(UNTIL(strcmp(text_of("lamp/state"), OWNER), 7000), "another mode doesn't work then");
    finish(p);
    }

    /* ---------- HMG-API's Ambient+, or any other lighting mod there: hands off ---------- */
    if (!strcmp(part, "other")) {
    fresh("solid\n");
    put("hmgapi/mods/ambient-plus/mod.json", "{\"apps\": [\"lightvibes.app\"]}\n");
    p = start();
    usleep(800000);
    CHECK(there("state/public/blocked") && !strcmp(text_of("started"), "") && !strcmp(text_of("lamp/state"), OWNER), "it didn't stand by for HMG-API's copy");
    unlink(at("hmgapi/mods/ambient-plus/mod.json"));
    CHECK(UNTIL(strcmp(text_of("lamp/state"), OWNER), 8000) && !there("state/public/blocked"), "the other one gone: it doesn't start");
    finish(p);
    fresh("solid\n");
    put("state/public/blocked", "old\n");       /* left from before a restart */
    p = start();
    CHECK(UNTIL(!there("state/public/blocked"), 3000), "the app is still told of a mod that is gone");
    finish(p);
    }

    /* ---------- the car's readings ---------- */
    if (!strcmp(part, "readings")) {
    fresh("solid\n");
    settings_load(settings_dir);
    double v = 0;
    CHECK(!car_link_ask("speed", b, sizeof b), "an answer without a helper");
    helper_keep(5000);
    CHECK(vehicle_read("speed", b, sizeof b) && parse_speed_reply(b, &v) && v > 43.19 && v < 43.21, "speed: \"%s\"", b);
    CHECK(vehicle_read("gear.park", b, sizeof b) && parse_park_reply(b) == 1, "Park: \"%s\"", b);
    put("car.txt", "gear.park 0\n");
    CHECK(vehicle_read("gear.park", b, sizeof b) && parse_park_reply(b) == 0, "not in Park: \"%s\"", b);
    CHECK(vehicle_read("speed", b, sizeof b) && !parse_speed_reply(b, &v), "no speed: \"%s\"", b);
    put("car.txt", "how late\nspeed 1.00\ngear.park 1\n");
    CHECK(!vehicle_read("speed", b, sizeof b), "an answer after 1.5 s was waited for");
    put("car.txt", "speed 2.00\ngear.park 0\n");
    usleep(800000);
    CHECK(vehicle_read("gear.park", b, sizeof b) && parse_park_reply(b) == 0, "a late answer was taken for another question's: \"%s\"", b);
    put("car.txt", "how hang\n");
    t0 = now_ms();
    for (int i = 0; i < ASK_MISSES; i++) CHECK(!vehicle_read("speed", b, sizeof b), "an answer from a car that hangs");
    int waited = (int)(now_ms() - t0);
    t0 = now_ms();
    for (int i = 0; i < 100; i++) vehicle_read("speed", b, sizeof b);
    CHECK(waited < ASK_MISSES * (ASK_MS + 100) && now_ms() - t0 < 50, "a hanging car is asked on and on (%d ms, then %d ms)", waited, (int)(now_ms() - t0));
    t0 = now_ms();
    light_rgb(9, 8, 7, 1);
    CHECK(!strncmp(text_of("lamp/state"), "9 8 7 ", 6) && now_ms() - t0 < 200, "a hanging car holds up the lamp (%d ms)", (int)(now_ms() - t0));
    helper_stop(0);
    put("car.txt", "how die\n");
    light_rgb(9, 8, 6, 1);      /* starts another helper */
    CHECK(!vehicle_read("speed", b, sizeof b) && !vehicle_read("speed", b, sizeof b), "an answer from a helper that died");
    usleep(100000); reap();
    put("car.txt", "speed 5.00\n");
    light_rgb(9, 8, 5, 1);
    CHECK(vehicle_read("speed", b, sizeof b) && parse_speed_reply(b, &v) && v == 5, "the next helper isn't asked: \"%s\"", b);
    helper_stop(0);
    }

    /* ---------- the motors' totals and Power, under either of the two: through the helper, which starts no program ---------- */
    if (!strcmp(part, "power")) {
    fresh("solid\n");
    settings_load(settings_dir);
    int v = 0;
    put("car.txt", "service.71 500\n");
    CHECK(hev_get(71, &v) && v == 500 && count("started", "com.hkmc.micom.hev") == 1, "without a helper: %d, %s", v, text_of("started"));
    CHECK(!hev_get(72, &v), "without a helper: a value the car doesn't have");
    P.nemesis = 0;                      /* as on HMG-API: the first lamp command starts the helper */
    light_rgb(9, 8, 7, 1);
    put("car.txt", "hev.71 1234\nhev.31 -5\nhev.66 ?\nservice.66 40\nservice.89 7\n");
    put("started", "");
    CHECK(hev_get(71, &v) && v == 1234 && hev_get(31, &v) && v == -5, "through the helper: %d", v);
    CHECK(!hev_get(89, &v) && !strcmp(text_of("started"), ""), "none through the helper: asked again, %s", text_of("started"));
    CHECK(hev_get(66, &v) && v == 40, "what the helper can't ask isn't asked with service call: %d", v);
    CHECK(!vehicle_read("speed", b, sizeof b), "on HMG-API the speed isn't the helper's to answer: %s", b);
    helper_stop(0);
    CHECK(!hev_get(71, &v), "an answer from a helper that has ended: %d", v);
    P.nemesis = 1;
#define DRIVE(kw) do { put("car.new", "hev.71 80\nhev.89 0\nhev.90 0\nhev.44 1\nhev.31 1000\nkw " kw "\n"); must(!rename(at("car.new"), at("car.txt")), "car.txt"); } while (0)
#define SHOWS(from, to) ({ int r_, g_, b_, ok_ = 0; if (sscanf(text_of("lamp/state"), "%d %d %d", &r_, &g_, &b_) == 3) \
    for (int k_ = from; k_ <= to; k_++) { int i_ = power_wheel_index(k_); if (WR[i_] == r_ && WG[i_] == g_ && WB[i_] == b_) ok_ = 1; } ok_; })
    fresh("power\n");
    settings_load(settings_dir);
    DRIVE("0");
    p = start();
    CHECK(UNTIL(SHOWS(0, 0), 8000), "standing: %s", text_of("lamp/state"));
    usleep(1500000);
    put("started", "");
    DRIVE("100"); t0 = now_ms();
    CHECK(UNTIL(SHOWS(80, 130), 3000) && now_ms() - t0 < 900, "0 to 100 kW took %d ms to show", (int)(now_ms() - t0));
    usleep(1500000);
    CHECK(SHOWS(90, 110), "100 kW: %s", text_of("lamp/state"));
    DRIVE("-40"); t0 = now_ms();
    CHECK(UNTIL(SHOWS(-60, -12), 3000) && now_ms() - t0 < 900, "100 kW to 40 kW of regeneration took %d ms to show", (int)(now_ms() - t0));
    CHECK(!has("started", "com.hkmc.micom.hev"), "with a helper there, programs are started all the same: %s", text_of("started"));
    CHECK(has("state/energy.log", " new=10/10") || has("state/energy.log", " new=9/9") || has("state/energy.log", " new=9/10"),
          "how often the totals changed isn't in the log: %.400s", text_of("state/energy.log"));
    t0 = now_ms();
    kill(p, SIGTERM);
    CHECK(UNTIL(!strcmp(text_of("lamp/state"), OWNER), 1000) && now_ms() - t0 < 200, "the owner's light took %d ms", (int)(now_ms() - t0));
    finish(p);
    }

    /* ---------- covers: having the app listen, and the helper for the head unit's own players ---------- */
    if (!strcmp(part, "covers")) {
    fresh("auto\n");
    settings_load(settings_dir);
    log_open();
#define PLAY(ms) do { long long e_ = now_ms() + (ms); while (now_ms() < e_) { reap(); helper_keep(0); players_tick(); usleep(10000); } } while (0)
#define SET(k, v) do { put("settings/" k, v "\n"); settings_load(settings_dir); } while (0)
    CHECK(car_link_tell("covers"), "said to a helper that isn't there");
    helper_keep(5000);
    CHECK(has("started", "LampBridge com.hkmc.micom.system ask\n"), "the helper's arguments: %s", text_of("started"));
    PLAY(500);
    CHECK(count("started", "asked for covers") == 1, "in the first half second the app is to be asked once: %s", text_of("started"));
    CHECK(count("state/ambientd.log", "can't listen for the phone's covers: no  [2J app") == 1, "why it can't isn't in the log, or not cleaned");
    put("car.txt", "how chatty\nspeed 7.00\n");
    CHECK(vehicle_read("speed", b, sizeof b) && !strcmp(b, "speed 7.00\n"), "a line for the log was taken for an answer: \"%s\"", b);
    CHECK(count("state/ambientd.log", "covers: late") == 3, "lines between the answers are lost");
    PLAY(1600);
    CHECK(count("started", "asked for covers") == 1, "asked again within a minute");
    CHECK(!has("started", "PlayerArt"), "the players' helper runs without being switched on");
    SET("players_art", "1"); PLAY(2600);
    CHECK(count("started", "PlayerArt") == 1, "switched on in the app, and it doesn't run");
    SET("players_art", "0"); PLAY(2600);
    CHECK(has("started", "ended ambientplus.app.PlayerArt"), "switched off, and it still runs");
    helper_stop(0);

    }

    /* ---------- no covers wanted: the app isn't started for them ---------- */
    if (!strcmp(part, "nocovers")) {
    static const char *const modes[] = { "solid\n", "rainbow\n", "speed\n" };
    for (int i = 0; i < 3; i++) {
        fresh(modes[i]);
        settings_load(settings_dir);
        light_rgb(1, 2, 3, 1);      /* starts the helper */
        PLAY(300);
        CHECK(has("started", "LampBridge") && !has("started", "asked for covers"), "the app is started for covers in %s", modes[i]);
        helper_stop(0);
        usleep(200000);
    }
    }

    /* ---------- a nearly full /data: nothing grows, the count is still kept ---------- */
    if (!strcmp(part, "full")) {
    fresh("solid\n");
    log_open();
    say("before");
    long size = (long)strlen(text_of("state/ambientd.log"));
    CHECK(size > 0, "no log");
    P.room_low = 1LL << 62; room_at = -1; guard_tick();
    CHECK(!data_room && has("state/ambientd.log", "nearly full"), "a full disk isn't noticed");
    size = (long)strlen(text_of("state/ambientd.log"));
    for (int i = 0; i < 100; i++) say("more");
    CHECK((long)strlen(text_of("state/ambientd.log")) == size, "the log grows on a full disk");
    CHECK(guard_start() == 0 && there("state/starts"), "full: the start isn't counted");
    P.room_low = 0; room_at = -1; guard_tick();
    say("after");
    CHECK(data_room && has("state/ambientd.log", "after"), "with room again, no log");
    }

    /* ---------- the app's settings over an update ---------- */
    if (!strcmp(part, "settings")) {
    fresh("auto\n");
    const char *app = at("app-data");
    snprintf(app_dir_, sizeof app_dir_, "%s", app);
    CHECK(keep_settings(app_dir_) == 0 && !there("state/kept"), "an app never opened: nothing to keep");
    CHECK(put_back_settings(app_dir_) == 0, "nothing kept: nothing to do");
    put("app-data/files/settings/mode", "beat\n");
    put("app-data/files/settings/auto_lead_ms", "70\n");
    put("app-data/files/presets/Mine", "mode=beat\n");
    put("app-data/files/active", "c:Mine\n");
    put("app-data/files/nowplaying/art", "a picture\n");
    put("app-data/shared_prefs/ui.xml", "<map/>\n");
    chmod(at("app-data/files/settings/mode"), 0600);
    chmod(at("app-data/files/settings"), 0700);
    chmod(at("app-data/shared_prefs"), 0771);
    must(!symlink("/etc/hosts", at("app-data/files/settings/link")), "link");
    CHECK(keep_settings(app_dir_) == 0, "keep");
    CHECK(has("state/kept/files/settings/mode", "beat") && has("state/kept/files/active", "c:Mine") && has("state/kept/shared_prefs/ui.xml", "<map/>")
          && !there("state/kept/files/nowplaying") && !there("state/kept/files/settings/link") && !there("state/keeping"), "what was kept");
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", app_dir_);
    must(!system(cmd), cmd);
    CHECK(put_back_settings(app_dir_) == 1 && there("state/kept"), "no app: they must stay kept");
    must(!mkdir(app_dir_, 0751), app_dir_);
    put("app-data/files/settings/auto_lead_ms", "10\n");        /* the new app has been opened already */
    CHECK(put_back_settings(app_dir_) == 0 && !there("state/kept"), "put back");
    CHECK(has("app-data/files/settings/mode", "beat") && has("app-data/files/settings/auto_lead_ms", "10") && has("app-data/files/presets/Mine", "mode=beat")
          && has("app-data/files/active", "c:Mine") && has("app-data/shared_prefs/ui.xml", "<map/>"), "what came back");
    CHECK(mode_of("app-data/files/settings/mode") == 0600 && mode_of("app-data/shared_prefs") == 0771, "with other rights: %o %o",
          mode_of("app-data/files/settings/mode"), mode_of("app-data/shared_prefs"));
    /* the power goes after the old app is removed; the update runs again, over an app that has only some of them */
    CHECK(keep_settings(app_dir_) == 0, "keep again");
    must(!system(cmd), cmd);
    put("app-data/files/settings/mode", "auto\n");
    CHECK(keep_settings(app_dir_) == 0 && has("state/kept/files/presets/Mine", "mode=beat") && has("state/kept/files/settings/mode", "auto"),
          "a second try threw away what the first had kept");
    CHECK(put_back_settings(app_dir_) == 0 && has("app-data/files/presets/Mine", "mode=beat"), "the preset is lost");
    static char big[KEEP_BYTES + 10];
    memset(big, 'x', sizeof big - 1);
    put("app-data/files/settings/zz", big);
    CHECK(keep_settings(app_dir_) == 1 && has("state/kept/files/settings/mode", "auto"), "one that can't be kept: the rest should be");
    }

    /* ---------- the report names NEMESIS and its packages ---------- */
    if (!strcmp(part, "report")) {
    put("packages/ambient.plus/NEMESIS.data", "");
    put("packages/some.thing/NEMESIS.data", "");
    first_output_line(P.nemesis_tool, "version", b, sizeof b);
    CHECK(!strcmp(b, "1.17.4"), "NEMESIS's version: \"%s\"", b);
    }

    snprintf(cmd, sizeof cmd, "rm -rf '%s'", T);
    if (!fails && system(cmd)) { }
    must(checks > 0, "no such part");
    if (fails) fprintf(rep, "%s: %d of %d checks FAILED (see %s)\n", part, fails, checks, T);
    else fprintf(rep, "%s: %d checks passed\n", part, checks);
    return fails > 0;
}
