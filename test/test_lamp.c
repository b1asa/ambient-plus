/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Host test of the lamp logic, no car: the gauges' colours, power and efficiency from the EV service, the trip and the
 * drive history, the owner's saved light, the lamp test and the report, Pulse's changes to the car's own settings, the
 * light from before Ambient+, the in-song lamp check, the effects, Christmas, songs one after another and the timing test
 * through the whole service loop, and the other-lighting-mod check. It links the service's modules (main.c is compiled in, with a pretend player) and moves every outside path and wait into a temporary folder (Paths P), where
 * three small scripts play the lamp: `service`, `logcat` and `getprop`.
 *   ./build.sh test builds and runs it
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "../src/ambientd.h"

static FILE *rep;                       /* the test's own output; the service's log lines go to say.log */
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; fprintf(rep, "FAIL %s:%d: ", __FILE__, __LINE__); \
    fprintf(rep, __VA_ARGS__); fprintf(rep, "\n"); fflush(rep); } } while (0)

static char T[256], SAY[300], settings_dir[300];

static void must(int ok, const char *what) {
    if (!ok) { fprintf(rep, "setup failed: %s (%s)\n", what, strerror(errno)); exit(2); }
}
static void at(char *out, size_t len, const char *name) { snprintf(out, len, "%s/%s", T, name); }
static void put(const char *name, const char *text) {
    char p[400];
    at(p, sizeof p, name);
    mkdir_for(p);
    FILE *f = fopen(p, "w");
    must(f != NULL, p);
    fputs(text, f);
    fclose(f);
}
static int slurp(const char *name, char *buf, int len) {      /* -1: no such file */
    char p[400];
    at(p, sizeof p, name);
    FILE *f = fopen(p, "r");
    if (!f) { buf[0] = 0; return -1; }
    size_t n = fread(buf, 1, len - 1, f);
    buf[n] = 0;
    fclose(f);
    return (int)n;
}
static int exists(const char *name) { char p[400]; at(p, sizeof p, name); return access(p, F_OK) == 0; }
static void gone(const char *name) { char p[400]; at(p, sizeof p, name); unlink(p); }
static void folder(const char *name) { char p[400]; at(p, sizeof p, name); mkdir_for(p); mkdir(p, 0755); }
static int rows_in(const char *name) {                       /* lines not starting with # */
    char b[8192];
    if (slurp(name, b, sizeof b) < 0) return -1;
    int n = 0;
    for (char *l = b; *l;) { char *nl = strchr(l, '\n'); if (*l != '#') n++; if (!nl) break; l = nl + 1; }
    return n;
}
/* a key=value line in a result file; a key given twice reads as its last value, as the app reads it */
static int result_is(const char *text, const char *key, const char *want) {
    char k[64];
    const char *found = NULL;
    snprintf(k, sizeof k, "%s=", key);
    for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (!strncmp(l, k, strlen(k))) found = l + strlen(k);
    if (!found) return 0;
    size_t n = strcspn(found, "\n");
    return strlen(want) == n && !strncmp(found, want, n);
}

/* ---------- the pretend lamp ---------- */
typedef struct { int r, g, b, br, dm, dim; } Lamp;
static void lamp_set(int r, int g, int b, int br, int dm, int dim) {
    char t[120];
    snprintf(t, sizeof t, "r=%d g=%d b=%d br=%d dm=%d dim=%d\n", r, g, b, br, dm, dim);
    put("lamp/state", t);
    put("lamp/log", "");
}
static Lamp lamp_now(void) {
    char b[200];
    Lamp l = { -1, -1, -1, -1, -1, -1 };
    slurp("lamp/state", b, sizeof b);
    sscanf(b, "r=%d g=%d b=%d br=%d dm=%d dim=%d", &l.r, &l.g, &l.b, &l.br, &l.dm, &l.dim);
    return l;
}
static int lamp_is(int r, int g, int b, int br, int dm, int dim) {
    Lamp l = lamp_now();
    return l.r == r && l.g == g && l.b == b && l.br == br && l.dm == dm && l.dim == dim;
}
static int lamp_shows(int idx) { Lamp l = lamp_now(); return l.r == WR[idx] && l.g == WG[idx] && l.b == WB[idx]; }
static void lamp_mode(const char *m) { setenv("LAMP_MODE", m, 1); }
static void fresh(const char *mode, int r, int g, int b, int br, int dm, int dim) {   /* a case's start */
    lamp_mode(mode);
    lamp_set(r, g, b, br, dm, dim);
    gone("state/user_light");
    check_cancel();
    base.valid = 0; base.dim = -1;
    we_set_dim = we_set_link = 0;
    forget_sent();
}
static int saved(Owner *o, int *dirty) { memset(o, 0, sizeof *o); *dirty = -1; return saved_load(o, dirty) == 0; }

static const char SERVICE[] =
    "#!/bin/sh\n"
    "D='%s/lamp'\n"
    ". \"$D/state\"\n"
    "if [ \"$LAMP_MODE\" = missing ]; then echo \"service: Service $2 does not exist\"; exit 0; fi\n"
    "if [ \"$2\" = com.hkmc.micom.hev ]; then\n"
    "    v=$(awk -v f=\"$5\" '$1 == f { print $2; exit }' \"$D/hev\" 2>/dev/null)\n"
    "    if [ -n \"$v\" ]; then printf \"Result: Parcel(00000000 %%08x   '....')\\n\" \"$v\"\n"
    "    else echo \"Result: Parcel(00000000 ffffffff   '....')\"; fi\n"
    "    exit 0\n"
    "fi\n"
    "dec() { echo $(( ($1 & 255) * 256 + ($1 >> 8 & 255) )); }\n"
    "case \"$3\" in\n"
    "76) if [ \"$LAMP_MODE\" != silent ]; then\n"
    "        n=$(( $(cat \"$D/n\" 2>/dev/null || echo 0) + 1 )); echo $n > \"$D/n\"\n"
    "        printf '12-21 10:%%02d:%%02d.%%03d D/SystemService(  651): SYS_SML_STATUS_M_RESP: 0x%%02x 0x%%02x 0x%%02x 0x%%02x 0x%%02x 0x%%02x 0x%%02x 0x%%02x 0x%%02x \\n' "
    "$((n / 60000 %% 60)) $((n / 1000 %% 60)) $((n %% 1000)) $((r >> 8)) $((r & 255)) $((g >> 8)) $((g & 255)) $((b >> 8)) $((b & 255)) $br $dim $dm >> \"$D/log\"\n"
    "    fi\n"
    "    echo \"Result: Parcel(00000000    '....')\"; exit 0 ;;\n"      /* reading changes nothing: a colour sent meanwhile stays */
    "77) case \"$5\" in\n"
    "        5) [ \"$LAMP_MODE\" = ignore_bright ] || br=$7 ;;\n"
    "        9) dm=$7 ;;\n"
    "        8) dim=$7 ;;\n"
    "    esac ;;\n"
    "78) R=$(dec $7); G=$(dec ${11}); B=$(dec ${15})\n"
    "    if [ \"$LAMP_MODE\" = takes ] && ! grep -qx \"$R $G $B\" \"$D/takes\"; then :\n"     /* a car with other colours */
    "    elif [ \"$LAMP_MODE\" != ignore_colour ]; then r=$R; g=$G; b=$B; fi ;;\n"
    "esac\n"
    "echo \"r=$r g=$g b=$b br=$br dm=$dm dim=$dim\" > \"$D/state\"\n"
    "echo \"Result: Parcel(00000000    '....')\"\n";

static void script(const char *name, const char *body) {
    char p[400];
    at(p, sizeof p, name);
    put(name, body);
    must(chmod(p, 0755) == 0, p);
}

/* the other-mod check's clock */
static long long fake_now;
static long long fake_clock(void) { return fake_now; }

/* ---------- the service's own effect loop, dry: what it sent, read back from its log lines ---------- */
typedef struct { long long t; int rgb, level; } Sent;
static Sent sent[4000];
static int nsent;
static long log_size(void) { fflush(stdout); struct stat st; return stat(SAY, &st) ? 0 : (long)st.st_size; }
static void read_sent(long from) {
    fflush(stdout);
    nsent = 0;
    FILE *f = fopen(SAY, "r");
    if (!f) return;
    fseek(f, from, SEEK_SET);
    char line[300];
    while (nsent < 4000 && fgets(line, sizeof line, f)) {
        const char *p;
        int r, g, b, d;
        long long t;
        if ((p = strstr(line, "DRY rgb ")) && sscanf(p, "DRY rgb %d %d %d t=%lld", &r, &g, &b, &t) == 4)
            sent[nsent++] = (Sent){ t, r << 16 | g << 8 | b, -1 };
        else if ((p = strstr(line, "DRY config mode 5 data ")) && sscanf(p, "DRY config mode 5 data %d t=%lld", &d, &t) == 2)
            sent[nsent++] = (Sent){ t, -1, d - 1 };
    }
    fclose(f);
}
static int said(long from, const char *what) {      /* log lines holding it, from a point on */
    char line[1200];
    int n = 0;
    fflush(stdout);
    FILE *f = fopen(SAY, "r");
    if (!f) return -1;
    fseek(f, from, SEEK_SET);
    while (fgets(line, sizeof line, f)) if (strstr(line, what)) n++;
    fclose(f);
    return n;
}
static int most_in_a_second(void) {
    int most = 0;
    for (int i = 0; i < nsent; i++) {
        int n = 0;
        for (int j = 0; j < nsent; j++) if (sent[j].t <= sent[i].t && sent[i].t - sent[j].t < 1000) n++;
        if (n > most) most = n;
    }
    return most;
}
/* ---------- the service loop itself, with a pretend player: what plays, and what the lamp showed meanwhile ---------- */
static int play_rate(int card, int device);
static int play_voice(int card, int device);
static cap_t *play_open(int card, int device, int rate, char *err, int len);
static int play_wait(cap_t *c, int ms);
static int play_read(cap_t *c, short *buf, int frames, char *err, int len);
static int play_ok(void) { return 0; }
#define main ambientd_main
#define music_rate play_rate
#define voice_on_link play_voice
#define cap_open play_open
#define cap_start(c) play_ok()
#define cap_wait play_wait
#define cap_read play_read
#define cap_recover(c) ((void)(c))
#define cap_close(c) ((void)(c))
#define loopback_set(card, name, on) play_ok()
#define log_open() play_ok()
#define meter_open() ((void)0)
#define energy_start() ((void)0)
#include "../src/main.c"
#undef main
#undef meter_open

/* Christmas, start to stop: when each part begins (ms), and what it is */
enum { X_BEFORE, X_SONG, X_PAUSED, X_RESUMED, X_AFTER, X_OFF, X_AGAIN, X_STOP, X_PARTS };
static const int x_from[X_PARTS] = { 0, 1000, 2600, 4400, 5600, 6400, 7900, 8900 };
static struct { int xmas, owner, other, fairy; } x_seen[X_PARTS];
static long long x_t0, x_looked;
static int x_part = -1, x_dirty = -1;
static const int x_owner[3] = { 64, 28, 239 };

/* Songs one after another, and the timing test: a scene is a list of parts, each with what the link plays (0: closed,
   VOICE: Siri or a call), what's heard on it, and a setting that changes or the app connecting as it begins */
enum { HUSH, SONG, CLICKS };
#define VOICE 24000
typedef struct { int from, rate, sound; const char *key, *value; int connect; } Part;
#define PARTS 16
static const Part *scene;               /* NULL: Christmas */
static int scene_n;
static const int y_owner[3] = { 70, 40, 220 };     /* not a wheel colour: a light of Ambient+'s is never taken for it */
static struct { int looks, owner, bright, dim, changes, first, last; long long owner_at; char line[120]; int line_ms; } y_seen[PARTS];

/* the app's side of the meter: connects when a part says so, and keeps the first line about the lamp and how long it took */
static int y_app = -1, y_app_part;
static long long y_app_at;
static void app_connect(void) {
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    snprintf(a.sun_path, sizeof a.sun_path, "%s", P.meter);
    if (y_app >= 0) close(y_app);
    y_app = socket(AF_UNIX, SOCK_STREAM, 0);
    must(y_app >= 0 && !connect(y_app, (struct sockaddr *)&a, sizeof a), "the meter's socket");
    fcntl(y_app, F_SETFL, O_NONBLOCK);
    y_app_part = x_part;
    y_app_at = now_ms();
}
static void app_listen(void) {
    static char buf[8192];
    static int n;
    if (y_app < 0) { n = 0; return; }
    ssize_t r = recv(y_app, buf + n, sizeof buf - 1 - n, 0);
    if (r > 0) n += (int)r;
    buf[n] = 0;
    char *l = !strncmp(buf, "lamp ", 5) ? buf : strstr(buf, "\nlamp ");
    if (l) {
        if (*l == '\n') l++;
        if (!strchr(l, '\n')) return;
        snprintf(y_seen[y_app_part].line, sizeof y_seen[0].line, "%.*s", (int)strcspn(l, "\n"), l);
        y_seen[y_app_part].line_ms = (int)(now_ms() - y_app_at);
        close(y_app);
        y_app = -1;
        n = 0;
    }
}

static int y_pos;      /* where play_read's kicks and clicks are, in frames */

static void scene_look(void) {
    static Lamp before;
    long long t = now_ms() - x_t0;
    if (x_part + 1 < scene_n && t >= scene[x_part + 1].from) {
        const Part *q = &scene[++x_part];
        if (q->key) { char k[80]; snprintf(k, sizeof k, "settings/%s", q->key); put(k, q->value); }
        if (q->connect) app_connect();
        if (q->sound == SONG) y_pos = 0;     /* its kicks are counted from here: a part can end in the middle of a flash */
        if (x_part == scene_n - 1) stop_flag = 1;
    }
    app_listen();
    if (t - x_looked < 25) return;
    x_looked = t;
    Lamp l = lamp_now();
    if (l.b < 0) return;
    if (!y_seen[x_part].looks++) y_seen[x_part].first = l.br;
    y_seen[x_part].last = l.br;
    if (l.r == y_owner[0] && l.g == y_owner[1] && l.b == y_owner[2]) {
        if (!y_seen[x_part].owner++) y_seen[x_part].owner_at = t - scene[x_part].from;
    } else if (l.br == 11) y_seen[x_part].bright++;
    else if (l.br == 2) y_seen[x_part].dim++;
    if (l.r != before.r || l.g != before.g || l.b != before.b || l.br != before.br) y_seen[x_part].changes++;
    before = l;
}

static void play_look(void) {
    if (scene) { scene_look(); return; }
    long long t = now_ms() - x_t0;
    if (x_part + 1 < X_PARTS && t >= x_from[x_part + 1]) {
        x_part++;
        if (x_part == X_AFTER) { Owner o; saved(&o, &x_dirty); }
        if (x_part == X_OFF) put("settings/enabled", "0\n");
        if (x_part == X_AGAIN) put("settings/enabled", "1\n");
        if (x_part == X_STOP) stop_flag = 1;
    }
    if (t - x_looked < 40) return;
    x_looked = t;
    Lamp l = lamp_now();
    if (l.b < 0) return;        /* caught while the pretend lamp was writing its state */
    int is_xmas = 0;
    for (int k = 0; k < 4; k++) { int c = christmas_colour(k); if (l.r == WR[c] && l.g == WG[c] && l.b == WB[c]) is_xmas = 1; }
    if (is_xmas) x_seen[x_part].xmas++;
    else if (l.r == x_owner[0] && l.g == x_owner[1] && l.b == x_owner[2]) x_seen[x_part].owner++;
    else x_seen[x_part].other++;
    x_seen[x_part].fairy = fairy;       /* as the part ended */
}
static int play_rate(int card, int device) {
    (void)card; (void)device;
    play_look();
    if (scene) return x_part < 0 || scene[x_part].rate == VOICE ? 0 : scene[x_part].rate;
    return x_part >= X_SONG && x_part <= X_RESUMED ? 48000 : 0;     /* the resumed song is cut off: the stream closes */
}
static int play_voice(int card, int device) { (void)card; (void)device; return scene && x_part >= 0 && scene[x_part].rate == VOICE; }
static long long play_clock(void) { play_look(); return fake_now; }      /* asked on every turn of the loop, switched off too */
static cap_t *play_open(int card, int device, int rate, char *err, int len) {
    (void)card; (void)device; (void)rate; (void)err; (void)len;
    return (cap_t *)x_seen;     /* never looked into */
}
static int play_wait(cap_t *c, int ms) { (void)c; (void)ms; sleep_ms(10); play_look(); return 1; }
static int play_read(cap_t *c, short *buf, int frames, char *err, int len) {   /* a kick twice a second, clicks, or a pause */
    (void)c; (void)err; (void)len;
    int what = scene ? scene[x_part].sound : x_part == X_SONG || x_part == X_RESUMED ? SONG : HUSH;
    for (int i = 0; i < frames; i++, y_pos++) {
        double s = (y_pos % 24000) / 48000.0;
        buf[2 * i] = buf[2 * i + 1] = what == SONG ? (short)(20000 * exp(-12 * s) * sin(2 * M_PI * 60 * s) + 300 * sin(y_pos * 0.3))
                                    : what == CLICKS && s < 0.03 ? (short)(20000 * exp(-s / 0.008) * (0.6 * sin(2 * M_PI * 2000 * s) + 0.4 * sin(2 * M_PI * 70 * s))) : 0;
    }
    return 0;
}

/* runs the service through a scene; returns where its log lines begin */
static long play(const char *name, const Part *parts, int n, int seconds) {
    fresh("ok", y_owner[0], y_owner[1], y_owner[2], 5, 1, 1);
    gone("state/original_light");
    fake_now += 3000;
    memset(y_seen, 0, sizeof y_seen);
    scene = parts; scene_n = n;
    x_part = -1; x_looked = 0;
    long from = log_size();
    x_t0 = now_ms();
    P.clock = play_clock;
    alarm(seconds);
    CHECK(service(settings_dir, NULL) == 0, "%s: the service didn't end well", name);
    alarm(0);
    P.clock = fake_clock;
    stop_flag = 0;
    scene = NULL;
    CHECK(lamp_is(y_owner[0], y_owner[1], y_owner[2], 5, 1, 1), "%s: after the stop the owner's light isn't back", name);
    return from;
}

/* ---------- songs one after another: the owner's light doesn't show between them ---------- */
static void songs_in(const char *mode) {
    const Part songs[] = {
        { 0, 0, HUSH, NULL, NULL, 1 },              /* 0 nothing yet; the app is opened */
        { 600, 48000, SONG, NULL, NULL, 0 },        /* 1 */
        { 1800, 48000, SONG, NULL, NULL, 1 },       /* 2 the app is opened in the middle of a song */
        { 2600, 0, HUSH, NULL, NULL, 0 },           /* 3 the stream closes between two songs, 0.1 s after a kick */
        { 3800, 48000, SONG, NULL, NULL, 0 },       /* 4 */
        { 4800, 0, HUSH, NULL, NULL, 0 },           /* 5 */
        { 5100, 44100, SONG, NULL, NULL, 0 },       /* 6 the next one on Android's own mixer */
        { 6000, 44100, HUSH, NULL, NULL, 0 },       /* 7 quiet, the stream still open, 0.1 s after a kick */
        { 7100, 44100, SONG, NULL, NULL, 0 },       /* 8 */
        { 7900, 0, HUSH, NULL, NULL, 0 },           /* 9 the music stops for good */
        { 11400, 48000, SONG, NULL, NULL, 0 },      /* 10 */
        { 12600, VOICE, HUSH, NULL, NULL, 0 },      /* 11 Siri */
        { 13600, 0, HUSH, NULL, NULL, 0 },
    };
    put("settings/mode", mode); put("settings/idle_seconds", "2\n");
    long from = play(mode, songs, sizeof songs / sizeof *songs, 60);
    for (int i = 2; i <= 8; i++)
        CHECK(y_seen[i].looks > 1 && !y_seen[i].owner, "%s, part %d: the owner's light showed %d times out of %d", mode, i, y_seen[i].owner, y_seen[i].looks);
    for (int i = 3; i <= 7; i += 4)     /* the kick's flash (Color Steps: level 10) mustn't stay on until the next song */
        CHECK(y_seen[i].changes && y_seen[i].last < y_seen[i].first && (strcmp(mode, "beat") || y_seen[i].last == C.bright_min + 1),
              "%s, part %d: when the music stopped the light didn't settle: level %d, at the end %d", mode, i, y_seen[i].first - 1, y_seen[i].last - 1);
    CHECK(y_seen[9].owner && y_seen[9].owner_at > 1500 && y_seen[9].owner_at < 2600, "%s: 2 s after the music the owner's light was back after %lld ms (seen %d times)",
          mode, y_seen[9].owner_at, y_seen[9].owner);
    CHECK(y_seen[11].owner && y_seen[11].owner_at < 500, "%s: Siri: the owner's light was back after %lld ms (seen %d times)", mode,
          y_seen[11].owner_at, y_seen[11].owner);
    CHECK(said(from, "music started") == 2, "%s: the lamp was taken over %d times, not 2", mode, said(from, "music started"));
    CHECK(!strcmp(y_seen[0].line, "lamp 4628dc 4"), "%s: the app opened with nothing playing is told \"%s\"", mode, y_seen[0].line);
    int rgb = -1, level = -1;
    CHECK(sscanf(y_seen[2].line, "lamp %x %d", (unsigned *)&rgb, &level) == 2 && level >= 0 && level <= 10 && y_seen[2].line_ms < 400,
          "%s: the app opened during a song is told \"%s\" after %d ms", mode, y_seen[2].line, y_seen[2].line_ms);
}

/* ---------- the timing test, whatever the mode: with nothing playing, over a click track, and its end ---------- */
static void timing_in(const char *mode) {
    char until[40];
    snprintf(until, sizeof until, "timing %lld\n", (long long)time(NULL) + 10);     /* whole seconds: it ends 9 to 10 s from now, after the clicks */
    const Part test[] = {
        { 0, 0, HUSH, NULL, NULL, 0 },
        { 1000, 0, HUSH, "lamp_test", until, 0 },   /* 1 the button is pressed, nothing plays */
        { strcmp(mode, "rainbow") ? 1500 : 1750, 0, HUSH, NULL, NULL, 0 },     /* 2 an effect looks at the settings every 500 ms */
        { 4000, 44100, CLICKS, NULL, NULL, 0 },     /* 3 a click track, which is never 2 s of unbroken sound */
        { 5500, 44100, CLICKS, NULL, NULL, 0 },     /* 4 */
        { 8000, 0, HUSH, NULL, NULL, 0 },           /* 5 */
        { 11000, 0, HUSH, NULL, NULL, 0 },          /* 6 over by itself */
        { 11600, 0, HUSH, NULL, NULL, 0 },
    };
    put("settings/mode", mode);
    gone("settings/lamp_test");
    play(mode, test, sizeof test / sizeof *test, 40);
    for (int i = 2; i <= 4; i += 2)
        CHECK(y_seen[i].bright >= 3 && y_seen[i].dim >= 3 && y_seen[i].changes >= 6 && !y_seen[i].owner,
              "timing test from %s, %s: %d looks at full, %d at low, %d changes, the owner's light %d times", mode,
              i == 2 ? "no music" : "clicks", y_seen[i].bright, y_seen[i].dim, y_seen[i].changes, y_seen[i].owner);
    CHECK(!strcmp(mode, "rainbow") ? !y_seen[6].dim : y_seen[6].owner == y_seen[6].looks && y_seen[6].looks, "timing test from %s: not over after its time (%d looks, owner's light %d, low %d)",
          mode, y_seen[6].looks, y_seen[6].owner, y_seen[6].dim);
    gone("settings/lamp_test");
}

static void effect_settings(const char *mode, int c1, int c2, int speed, int lo, int hi);

/* ---------- fast light changes, off as they come and then on, in the service itself ---------- */
static void fast_in_service(void) {
    const Part quick[] = {                          /* Pulse needs them */
        { 0, 48000, SONG, NULL, NULL, 0 },
        { 500, 48000, SONG, NULL, NULL, 0 },            /* 1 off: the owner's light, whatever plays */
        { 2500, 48000, SONG, "fast_changes", "1\n", 0 },
        { 3300, 48000, SONG, NULL, NULL, 0 },           /* 3 on: it pulses */
        { 6300, 48000, SONG, "fast_changes", "0\n", 0 },
        { 7100, 48000, SONG, NULL, NULL, 0 },           /* 5 off again */
        { 8300, 48000, SONG, NULL, NULL, 0 },
    };
    put("settings/fast_rate", "2\n"); put("settings/fast_changes", "0\n");
    put("settings/mode", "pulse\n"); put("settings/pulse_color", "12\n"); put("settings/brightness_min", "1\n");
    long from = play("Pulse without and with fast light changes", quick, sizeof quick / sizeof *quick, 40);
    CHECK(y_seen[1].looks >= 2 && y_seen[1].owner == y_seen[1].looks && !y_seen[1].changes, "off: Pulse changed the light %d times, the owner's was seen %d times of %d",
          y_seen[1].changes, y_seen[1].owner, y_seen[1].looks);
    CHECK(!y_seen[3].owner && y_seen[3].bright && y_seen[3].dim && y_seen[3].changes >= 4 && y_seen[3].changes <= 7, "on: %d changes in 3 s, %d looks at full, %d at low, the owner's light %d times",
          y_seen[3].changes, y_seen[3].bright, y_seen[3].dim, y_seen[3].owner);
    CHECK(y_seen[5].looks >= 2 && y_seen[5].owner == y_seen[5].looks && !y_seen[5].changes, "off again: %d changes, the owner's light %d times of %d", y_seen[5].changes, y_seen[5].owner, y_seen[5].looks);
    CHECK(said(from, "music started") == 1, "Pulse took the lamp %d times, not once", said(from, "music started"));

    const Part calm[] = {                           /* Auto, Siri in the middle of a song, a pause, then Solid and Speed's place */
        { 0, 48000, SONG, NULL, NULL, 0 },
        { 1000, 48000, SONG, NULL, NULL, 0 },           /* 1 the song */
        { 5000, VOICE, HUSH, NULL, NULL, 0 },           /* 2 Siri */
        { 6500, 0, HUSH, NULL, NULL, 0 },               /* 3 a pause longer than idle_seconds */
        { 9500, 48000, SONG, NULL, NULL, 0 },           /* 4 the next song */
        { 10500, 48000, SONG, "mode", "solid\n", 0 },   /* 5 the lamp passes straight on to an effect */
        { 11500, 48000, SONG, NULL, NULL, 0 },
    };
    put("settings/mode", "auto\n"); put("settings/idle_seconds", "1\n"); put("settings/effect_color1", "12\n");
    long before = stats.sent;
    from = play("Auto without fast light changes", calm, sizeof calm / sizeof *calm, 40);
    for (int i = 1; i <= 5; i++) CHECK(y_seen[i].looks >= 2 && !y_seen[i].owner, "calm, part %d: the owner's light showed %d times out of %d", i, y_seen[i].owner, y_seen[i].looks);
    for (int i = 1; i <= 4; i++) CHECK(y_seen[i].changes <= (i == 1), "calm, part %d: %d changes", i, y_seen[i].changes);
    CHECK(said(from, "music started") == 1 && said(from, "the owner's light is back") == 1, "calm: taken %d times, given back %d times, not once", said(from, "music started"),
          said(from, "the owner's light is back"));
    CHECK(stats.sent - before <= 20, "calm: %ld commands for a song, a pause and Solid, starting and stopping included", stats.sent - before);
    int left = -1;
    char line[100] = "";
    CHECK(slurp("state/changes", line, sizeof line) > 0 && sscanf(line, "%d", &left) == 1 && left >= 60 - (stats.sent - before) - 12 && left < 60, "what is left of the hour isn't kept: %s", line);
}

/* ---------- the allowances themselves, on a clock of their own ---------- */
static int most_in_an_hour(const long long *when, int n) {
    int most = 0;
    for (int i = 0, j = 0; i < n; i++) { while (when[i] - when[j] >= 3600000) j++; if (i - j + 1 > most) most = i - j + 1; }
    return most;
}

static void allowances(void) {
    static long long when[200000];
    int n = 0;
    Config keep = C;
    g_dry = 1;
    dry_t = 1000000;
    C.fast_changes = 0; C.max_changes_per_s = 10;
    rate_reset();
    for (int i = 0; i < 10 * 3600 * 4; i++, dry_t += 250)   /* ten hours of wanting a change four times a second */
        if (rate_ok(dry_t, 1)) { rate_note(dry_t); change_note(); when[n++] = dry_t; }
    CHECK(most_in_an_hour(when, n) <= 120 && n >= 640 && n <= 661, "off: %d in the busiest hour, %d in ten hours", most_in_an_hour(when, n), n);
    /* giving the light back is never held up, and counts: nothing else goes out until that is made up for */
    for (int i = 0; i < 8; i++) change_note();
    CHECK(!change_ok(0) && change_wait() > 7 * 60 && change_wait() <= 9 * 60, "after giving back with nothing left: a wait of %d s", change_wait());
    CHECK(!take_ok(), "nothing left, yet the lamp may be taken");
    dry_t += 21 * 60000; CHECK(take_ok() && change_wait() == 0, "after 21 minutes the lamp may not be taken: %.1f left, a wait of %d s", change_room(), change_wait());

    C.fast_changes = 1; C.fast_rate = 2; n = 0;
    for (int i = 0; i < 3600 * 100; i++, dry_t += 10) if (rate_ok(dry_t, 1)) { rate_note(dry_t); change_note(); when[n++] = dry_t; }
    CHECK(n >= 7190 && n <= 7205, "on: %d in an hour, not 2 a second", n);
    int worst = 0;
    for (int i = 0, j = 0; i < n; i++) { while (when[i] - when[j] >= 10000) j++; if (i - j + 1 > worst) worst = i - j + 1; }
    CHECK(worst <= 24, "on: %d in ten seconds", worst);
    C.fast_changes = 0;
    CHECK(change_room() > 59, "an hour of fast changes used up the other allowance: %.1f left", change_room());
    g_dry = 0;

    /* kept over a restart */
    static const struct { const char *text; int ago, want; } kept[] = {
        { "40 %lld\n", 0, 40 }, { "40 %lld\n", 600, 50 }, { "40 %lld\n", 86400, 60 }, { "40 %lld\n", -86400, 40 },
        { "-5 %lld\n", 0, 12 }, { "rubbish\n", 0, 60 }, { "2147483647 %lld\n", 0, 60 } };
    for (int i = 0; i < (int)(sizeof kept / sizeof *kept); i++) {
        char t[80];
        snprintf(t, sizeof t, kept[i].text, (long long)time(NULL) - kept[i].ago);
        put("state/changes", t);
        change_load();
        CHECK(fabs(change_room() - kept[i].want) < 0.2, "kept %.12s, %d s ago: %.1f to hand, not %d", kept[i].text, kept[i].ago, change_room(), kept[i].want);
    }
    gone("state/changes"); change_load();
    CHECK(change_room() > 59, "a first start has %.1f to hand", change_room());

    static const struct { const char *mode; int waits; } modes[] = {
        { "auto", 0 }, { "christmas", 0 }, { "nightdrive", 0 }, { "speed", 0 }, { "efficiency", 0 }, { "solid", 0 }, { "spectrum", 1 }, { "pulse", 1 },
        { "beat", 1 }, { "power", 1 }, { "pedal", 1 }, { "alternate", 1 }, { "breathe", 1 }, { "rainbow", 1 }, { "rubbish", 1 } };
    for (int i = 0; i < (int)(sizeof modes / sizeof *modes); i++) for (int fast = 0; fast < 2; fast++) {
        snprintf(C.mode, sizeof C.mode, "%s", modes[i].mode);
        C.fast_changes = fast;
        CHECK(mode_waits() == (modes[i].waits && !fast), "%s, fast light changes %s: waits %d", modes[i].mode, fast ? "on" : "off", mode_waits());
    }

    /* Speed's four steps, and back and forth over an edge */
    C = keep;
    C.fast_changes = 0; C.speed_limit = -1; C.speed_low = 0; C.speed_high = 80; C.speed_color_low = 44; C.speed_color_high = 22;
    strcpy(C.speed_unit, "mph");
    int seen[5], ns = 0, held = -1, turns = 0;
    for (double mph = 0; mph <= 100; mph += 0.5) {
        int c = speed_light_index(mph * KMH_PER_MPH, held);
        if (c != held && ns < 5) seen[ns++] = c;
        held = c;
    }
    CHECK(ns == 4 && seen[0] == 44 && seen[3] == 22, "0 to 100 mph: %d steps, #%d to #%d", ns, seen[0], ns ? seen[ns - 1] : -1);
    held = speed_light_index(19 * KMH_PER_MPH, -1);
    for (int i = 0; i < 100; i++) { int c = speed_light_index((i & 1 ? 21.5 : 18.5) * KMH_PER_MPH, held); turns += c != held; held = c; }
    CHECK(turns <= 1, "back and forth between 18.5 and 21.5 mph: %d changes", turns);
    CHECK(speed_light_index(5 * KMH_PER_MPH, seen[3]) == 44, "a drop from the last step to 5 mph isn't seen");
    C.fast_changes = 1;
    CHECK(speed_light_index(40 * KMH_PER_MPH, -1) == speed_wheel_index(40 * KMH_PER_MPH), "with fast light changes: every colour");

    /* the effects at 2 a second: within it, still moving, and two colours still swapped near the dimmest */
    static const char *const fx[] = { "alternate", "breathe", "rainbow", "solid", "christmas" };
    g_dry = 1; setenv("AP_PARK", "1", 1);
    for (int e = 0; e < 5; e++) for (int s = 0; s <= 2; s++) {
        C.fast_changes = 1; C.fast_rate = 2;
        effect_settings(fx[e], 5, 40, s, 1, 10);
        effect_forget();
        dry_t += 60000; change_room();
        long long t0 = dry_t;
        int active = 0, late = 0, level = 1;
        long from = log_size();
        for (long long t = 0; t < 60000;) { dry_t = t0 + t; t += effect_step(t0 + t, &active); }
        read_sent(from);
        for (int i = 0; i < nsent; i++) { if (sent[i].rgb < 0) level = sent[i].level; else if (level > 4) late++; }
        CHECK(nsent <= 125 && (e == 3 ? nsent <= 4 : nsent >= 7), "%s speed %d at 2 a second: %d commands in a minute", fx[e], s, nsent);
        if (e == 1) CHECK(late <= nsent / 20, "breathe speed %d: %d colours came at more than level 4", s, late);
    }
    C.fast_changes = 0;
    effect_settings("christmas", 5, 40, 2, 1, 10);
    effect_forget();
    { dry_t += 3600000; change_room();
      long long t0 = dry_t; int active = 0; long from = log_size();
      for (long long t = 0; t < 3600000;) { dry_t = t0 + t; t += effect_step(t0 + t, &active); }
      read_sent(from);
      CHECK(nsent >= 28 && nsent <= 34, "Christmas without music and without fast light changes: %d commands in an hour", nsent); }
    g_dry = 0; unsetenv("AP_PARK");
    C = keep;
    effect_forget(); rate_reset(); base.valid = 0; forget_sent();
}

static void effect_settings(const char *mode, int c1, int c2, int speed, int lo, int hi) {
    snprintf(C.mode, sizeof C.mode, "%s", mode);
    C.effect_color1 = c1; C.effect_color2 = c2; C.effect_speed = speed;
    C.bright_min = lo; C.bright_max = hi;
}

/* A drive at one power, then from 3 s on at another, with the motors' totals in whole Wh: how many ms until 80% of the
   change shows (9999: never), and the furthest off (kW) while it was the same for a while. */
static int power_drive(double from, double to, double front, int car, int look, int phase, double *off) {
    double wh[2] = { 5000 + phase * .1, 800 + phase * .37 }, kw;
    long told[2] = { 5000, 800 };
    int shown = 9999;
    *off = 0;
    power_reset();
    for (int ms = 0; ms < 8000; ms++) {
        double now = ms < 3000 ? from : to;
        wh[0] += now * front / 3600;
        wh[1] += now * (1 - front) / 3600;
        for (int k = 0; k < 2; k++) if (ms % car == (phase * (7 + 6 * k)) % car) told[k] = (long)floor(wh[k]);
        if (ms % look) continue;
        for (int k = 0; k < 2; k++) power_add(k, 10000 + ms, told[k]);
        if (!power_now(10000 + ms, &kw)) continue;
        if (ms >= 3000 && shown == 9999 && fabs(kw - from) >= .8 * fabs(to - from)) shown = ms - 3000;
        if (((ms > 1900 && ms < 3000) || ms > 6500) && fabs(kw - now) > *off) *off = fabs(kw - now);
    }
    return shown;
}

/* no argument: everything; `logic`, `songs MODE` or `timing MODE`: that part, so the parts can run side by side */
int main(int argc, char **argv) {
    rep = fdopen(dup(1), "w");
    must(rep != NULL, "stdout");
    setvbuf(rep, NULL, _IOLBF, 0);
    snprintf(T, sizeof T, "/tmp/ap-lamp-XXXXXX");    /* short: P.usb holds 64 bytes, as /storage/usb0 needs */
    must(mkdtemp(T) != NULL, "mkdtemp");
    at(SAY, sizeof SAY, "say.log");
    must(freopen(SAY, "w", stdout) != NULL, SAY);

    paths_default();
    char svc[8192];
    snprintf(svc, sizeof svc, SERVICE, T);
    script("bin/service", svc);
    script("bin/logcat", "#!/bin/sh\ncat \"$(dirname \"$0\")/../lamp/log\" 2>/dev/null\n");
    script("bin/getprop", "#!/bin/sh\necho \"value-of-$1\"\n");
    at(P.service, sizeof P.service, "bin/service");
    at(P.logcat, sizeof P.logcat, "bin/logcat");
    at(P.getprop, sizeof P.getprop, "bin/getprop");
    at(P.app_process, sizeof P.app_process, "bin/no-app-process");   /* no lamp helper: commands go through service */
    at(P.hmgapi, sizeof P.hmgapi, "hmgapi");
    at(P.build_prop, sizeof P.build_prop, "build.prop");
    at(P.state, sizeof P.state, "state");
    at(P.pub, sizeof P.pub, "pub");
    at(P.boot_id, sizeof P.boot_id, "boot_id");
    at(P.asound, sizeof P.asound, "asound");
    for (int i = 0; i < 3; i++) P.usb[i][0] = 0;
    P.read_wait_ms = 1; P.hold_ms = 1; P.boot_retry_ms = 1; P.check_ms = 0;
    P.clock = fake_clock;
    folder("state"); folder("pub"); folder("diag"); folder("hmgapi/mods"); folder("settings");
    put("lamp/n", "0\n");
    put("lamp/hev", "");
    put("build.prop", "ro.build.product=CVEV.USA.S5W_M.V009.001.260507\n");
    at(settings_dir, sizeof settings_dir, "settings");
    put("settings/fast_changes", "1\n"); put("settings/fast_rate", "25\n");     /* what is heard and when it's sent, without the pacing; allowances() and fast_in_service() have that */
    settings_load(settings_dir);
    at(diag_dir, sizeof diag_dir, "diag");
    char ours[128];
    snprintf(ours, sizeof ours, "%s", P.service);
    char cmd[400];
    snprintf(P.meter, sizeof P.meter, "%s/meter", T);
    if (argc > 2) {
        meter_open();
        put("settings/palette", "kia\n");
        if (!strcmp(argv[1], "songs")) songs_in(argv[2]);
        else if (!strcmp(argv[1], "timing")) timing_in(argv[2]);
        else if (!strcmp(argv[1], "fast")) { allowances(); fast_in_service(); }
        else must(0, argv[1]);
        goto end;
    }

    /* ---------- palette detection, from build.prop (HMG-API's JSON missing) ---------- */
    static const struct { const char *prop; int hyundai; } makes[] = {
        { "ro.build.product=CVEV.USA.S5W_M.V009.001.260507\n", 0 },
        { "ro.build.product=NEEV.USA.S5W_M.V009.001.260507\n", 1 },
        { "ro.product.device=wp_daudioplus_neev23se_us\n", 1 },
        { "ro.product.name=wp_daudioplus_kia_us\nro.build.product=KIA.USA.0000.V015.012.260507\n", 0 },
        { "ro.build.product=CEEV.USA.S5W_M.V001.001.260507\n", 1 },
    };
    snprintf(C.palette, sizeof C.palette, "auto");
    for (unsigned i = 0; i < sizeof makes / sizeof makes[0]; i++) {
        put("build.prop", makes[i].prop);
        CHECK(wheel_pick() == makes[i].hyundai, "palette from %s: %s", makes[i].prop, wheel_pick() ? "hyundai" : "kia");
    }
    snprintf(C.palette, sizeof C.palette, "kia");
    CHECK(wheel_pick() == 0, "palette kia set: kia");
    put("build.prop", "ro.build.product=CVEV.USA.S5W_M.V009.001.260507\n");

    /* ---------- the speed colour, on both wheels: 0-80 mph, 44 to 22 ---------- */
    for (int hy = 0; hy < 2; hy++) {
        wheel_use(hy);
        const char *w = hy ? "hyundai" : "kia";
        snprintf(C.speed_unit, sizeof C.speed_unit, "mph");
        C.speed_low = 0; C.speed_high = 80; C.speed_color_low = 44; C.speed_color_high = 22;
        CHECK(speed_wheel_index(0) == 44, "%s: 0 mph: %d", w, speed_wheel_index(0));
        CHECK(speed_wheel_index(80 * KMH_PER_MPH) == 22, "%s: 80 mph: %d", w, speed_wheel_index(80 * KMH_PER_MPH));
        CHECK(speed_wheel_index(200) == 22, "%s: 200 km/h: %d", w, speed_wheel_index(200));
        int prev = 44, last = -1, run = 0, longest = 0;
        for (int mph = 0; mph <= 80; mph++) {
            int c = speed_wheel_index(mph * KMH_PER_MPH);
            CHECK(!wheel_pale(c), "%s: %d mph: pale colour %d", w, mph, c);
            CHECK(c <= prev && c >= 22 && c <= 44, "%s: %d mph: %d (after %d)", w, mph, c, prev);
            run = c == last ? run + 1 : 1;
            if (run > longest) longest = run;
            last = prev = c;
        }
        CHECK(longest <= 8, "%s: one colour held for %d of the 81 steps", w, longest);
    }
    wheel_use(0);
    C.speed_color_low = 60; C.speed_color_high = 4;
    { int c = speed_wheel_index(40 * KMH_PER_MPH); CHECK(c >= 60 || c <= 4, "60 to 4 at 40 mph, the short way: %d", c); }
    C.speed_color_low = 35; C.speed_color_high = 22;
    CHECK(speed_wheel_index(0) == 35, "a pale end the owner picked is kept: %d", speed_wheel_index(0));
    C.speed_color_low = 44;
    snprintf(C.speed_unit, sizeof C.speed_unit, "kmh"); C.speed_high = 100;
    CHECK(speed_wheel_index(100) == 22, "km/h, high 100: 100 km/h gives %d", speed_wheel_index(100));
    snprintf(C.speed_unit, sizeof C.speed_unit, "mph"); C.speed_low = C.speed_high = 50;
    CHECK(speed_wheel_index(49 * KMH_PER_MPH) == 44 && speed_wheel_index(50 * KMH_PER_MPH) == 22, "low = high = 50 mph: %d, %d",
          speed_wheel_index(49 * KMH_PER_MPH), speed_wheel_index(50 * KMH_PER_MPH));

    /* ---------- the car's speed-limit sign: what counts as one, and the range without it ---------- */
    snprintf(C.speed_unit, sizeof C.speed_unit, "mph"); C.speed_low = 0; C.speed_high = 80;
    CHECK(parse_limit_reply("speed.limit 45\n") == 45 && parse_limit_reply("speed.limit 90") == 90, "a sign of 45 mph, and of 90");
    CHECK(!parse_limit_reply("speed.limit -\n") && !parse_limit_reply("") && !parse_limit_reply("speed.limit \n") && !parse_limit_reply("speed 45\n")
          && !parse_limit_reply("speed.limit 45x") && !parse_limit_reply("speed.limit -45"), "no sign is taken for one");
    CHECK(!parse_limit_reply("speed.limit 100\n") && !parse_limit_reply("speed.limit 3"), "100 mph, or 3: not a sign");
    { char ln[64];
      C.speed_limit = 5;
      CHECK(speed_over() == 5, "5 over in mph: %d", speed_over());
      limit_forget(); limit_tick(1000);     /* there is no helper to ask: as in a car that shows none */
      double lo, hi; speed_range(&lo, &hi);
      CHECK(!limit_shown() && lo == 0 && hi == 80 && speed_wheel_index(80 * KMH_PER_MPH) == 22, "no sign: the owner's range, %.1f to %.1f", lo, hi);
      speed_line(ln, sizeof ln, 42 * KMH_PER_MPH, 30);
      CHECK(!strcmp(ln, "speed 42.00 30 0\n"), "the app's line without a sign: %s", ln);
      snprintf(C.speed_unit, sizeof C.speed_unit, "kmh");
      CHECK(speed_over() == 10 && parse_limit_reply("speed.limit 130") == 130 && !parse_limit_reply("speed.limit 165"), "km/h: twice as far over, and signs to 160");
      C.speed_limit = -1;
      speed_line(ln, sizeof ln, 42, 30);
      CHECK(!strcmp(ln, "speed 42.00 30\n") && !limit_shown(), "the app's line with the setting off: %s", ln);
      limit_forget(); }

    /* ---------- power from the motors' totals ---------- */
    double kw = 0;
    power_reset();
    CHECK(!power_now(1000, &kw), "power without a sample");
    power_add(0, 1000, 5000); power_add(1, 1000, 80);
    CHECK(!power_now(1900, &kw), "power in under a second");
    CHECK(power_now(2000, &kw) && kw == 0, "standing: %.2f kW", kw);
    /* rows: kW before and after, the front motor's share, the car's own pace (ms), how often it's read (ms), and what must
       hold: most of the change shown after so many ms, and never further off (kW) while the power stays the same */
    static const struct { double from, to, front; int car, look, shown, off; } drives[] = {
        { 0, 100, 0, 10, 100, 550, 8 }, { 100, 0, 0, 10, 100, 550, 8 }, { 0, 100, .4, 10, 100, 650, 10 },
        { 80, -50, .4, 10, 100, 650, 10 }, { 0, 40, .4, 10, 100, 1100, 8 }, { 5, 30, 0, 10, 100, 900, 4 }, { 30, 5, 0, 10, 100, 1000, 4 },
        { 0, 100, 0, 200, 100, 850, 30 }, { 0, 100, 0, 500, 100, 1700, 20 }, { 0, 100, 0, 1000, 100, 2200, 20 },
        { 0, 100, 0, 10, 270, 1900, 8 },        /* without the helper */
    };
    for (int i = 0; i < (int)(sizeof drives / sizeof drives[0]); i++)
        for (int phase = 0; phase < 10; phase++) {
            double off;
            int shown = power_drive(drives[i].from, drives[i].to, drives[i].front, drives[i].car, drives[i].look, phase, &off);
            CHECK(shown <= drives[i].shown && off <= drives[i].off, "%.0f to %.0f kW, front %.1f, a car of %d ms read every %d ms, phase %d: shown after %d ms, %.1f kW off",
                  drives[i].from, drives[i].to, drives[i].front, drives[i].car, drives[i].look, phase, shown, off);
        }
    /* nobody read the totals for 10 s at 60 kW: not taken for all of it in a second */
    power_reset();
    for (int ms = 0; ms <= 3000; ms += 100) power_add(1, 1000 + ms, 5000 + ms / 60);
    power_add(1, 14000, 5000 + 13000 / 60);
    CHECK(power_now(14000, &kw) && fabs(kw - 60) < 6, "after 10 s without a reading: %.2f kW", kw);
    power_add(1, 14100, 20);
    CHECK(!power_now(14100, &kw), "a total that restarted: %.2f kW", kw);
    for (int ms = 100; ms <= 2000; ms += 100) power_add(1, 14100 + ms, 20 + ms / 100);
    CHECK(power_now(16100, &kw) && fabs(kw - 36) < 2, "on from the restarted total: %.2f kW", kw);

    /* ---------- the car's average efficiency ---------- */
    CHECK(fabs(avg_eff_of(2, 26, 0) - 2.6) < 1e-9, "unit 2, 26: %f", avg_eff_of(2, 26, 0));
    CHECK(fabs(avg_eff_of(2, 26, 1) - 2.6 * KMH_PER_MPH) < 1e-9, "unit 2, 26, in km");
    CHECK(fabs(avg_eff_of(1, 244, 0) - 100 / (24.4 * KMH_PER_MPH)) < 1e-9, "unit 1 (kWh/100 km), 244");
    CHECK(fabs(avg_eff_of(1, 244, 1) - 100 / 24.4) < 1e-9, "unit 1, 244, in km");
    CHECK(fabs(avg_eff_of(3, 42, 0) - 4.2 / KMH_PER_MPH) < 1e-9, "unit 3, 42");

    /* ---------- units on auto ---------- */
    snprintf(C.speed_unit, sizeof C.speed_unit, "auto"); snprintf(C.eff_unit, sizeof C.eff_unit, "auto");
    car_unit = 0; CHECK(!speed_in_kmh() && !eff_in_km(), "car's unit unknown: miles");
    car_unit = 1; CHECK(speed_in_kmh() && eff_in_km(), "car in km: km");
    car_unit = 2; CHECK(!speed_in_kmh() && !eff_in_km(), "car in miles: miles");
    snprintf(C.speed_unit, sizeof C.speed_unit, "kmh"); snprintf(C.eff_unit, sizeof C.eff_unit, "km");
    CHECK(speed_in_kmh() && eff_in_km(), "km set: km whatever the car");
    car_unit = 0;

    /* ---------- the gauge walk ---------- */
    CHECK(gauge_walk(-50, -50, 150, 50, 22) == 50 && gauge_walk(150, -50, 150, 50, 22) == 22 && gauge_walk(999, -50, 150, 50, 22) == 22,
          "gauge walk ends");
    { int prev = 50;
      for (int v = -50; v <= 150; v += 5) {
          int c = gauge_walk(v, -50, 150, 50, 22);
          CHECK(c <= prev && c >= 22 && !wheel_pale(c), "gauge walk at %d: %d", v, c);
          prev = c;
      } }

    /* ---------- power colours ---------- */
    C.power_low = -50; C.power_high = 150; C.power_color_low = 0; C.power_color_zero = 44; C.power_color_high = 22;
    CHECK(power_wheel_index(-50, -1) == 0 && power_wheel_index(0, -1) == 44 && power_wheel_index(150, -1) == 22 && power_wheel_index(-200, -1) == 0,
          "power colours: %d %d %d %d", power_wheel_index(-50, -1), power_wheel_index(0, -1), power_wheel_index(150, -1), power_wheel_index(-200, -1));
    for (int v = -50; v <= -5; v += 5) {
        int c = power_wheel_index(v, -1);
        CHECK((c == 0 || c >= 44) && !wheel_pale(c), "regeneration %d kW: %d", v, c);
    }
    for (int v = 5; v <= 150; v += 5) { int c = power_wheel_index(v, -1); CHECK(c >= 22 && c <= 44, "driving %d kW: %d", v, c); }
    C.power_low = 10;
    CHECK(power_wheel_index(-20, -1) == 0 && power_wheel_index(150, -1) == 22, "no regeneration in the range: %d %d",
          power_wheel_index(-20, -1), power_wheel_index(150, -1));

    /* ---------- a reading on the edge between two colours doesn't flicker; the ends are always reached ---------- */
    { int held = -1, flips = 0;
      C.pedal_low = 0; C.pedal_high = 60; C.pedal_color_low = 44; C.pedal_color_high = 22;
      double edge = 0;
      for (double v = 0; v < 60; v += .01) if (pedal_wheel_index(v, -1) != pedal_wheel_index(v + .01, -1)) { edge = v; if (v > 25) break; }
      for (int i = 0; i < 200; i++) { int c = pedal_wheel_index(edge + (i % 2 ? .3 : -.3), held); flips += held >= 0 && c != held; held = c; }
      CHECK(edge > 25 && !flips, "0.3%% to either side of %.2f%%: %d changes", edge, flips);
      held = -1;
      for (double v = 0; v <= 100; v += .39) { int c = pedal_wheel_index(v, held); CHECK(held < 0 || c <= held, "pressing further, back from %d to %d at %.1f%%", held, c, v); held = c; }
      CHECK(held == 22, "on the floor: %d", held);
      for (double v = 100; v >= 0; v -= .39) held = pedal_wheel_index(v, held);
      CHECK(pedal_wheel_index(0, held) == 44, "foot off: %d", pedal_wheel_index(0, held));
      C.pedal_low = C.pedal_high = 50;
      CHECK(pedal_wheel_index(20, -1) == 44 && pedal_wheel_index(80, 44) == 22, "low = high = 50%%: %d, %d", pedal_wheel_index(20, -1), pedal_wheel_index(80, 44));
      C.pedal_low = 0; C.pedal_high = 60; }

    /* ---------- the pedal: what the car's number means ---------- */
    { double pct = -1;
      char told[64];
      gone("state/pedal_scale"); pedal_load();
      CHECK(!pedal_percent(-1, 1000, &pct) && !pedal_percent(300, 1000, &pct) && !pedal_percent(NAN, 1000, &pct), "a number no pedal gives");
      pedal_told(told, sizeof told); CHECK(!strcmp(told, "none"), "nothing yet: %s", told);
      CHECK(pedal_percent(0, 1000, &pct) && pct == 0 && !exists("state/pedal_scale"), "foot off says nothing of the scale: %.1f", pct);
      CHECK(pedal_percent(40, 1100, &pct) && pct == 40 && !exists("state/pedal_scale"), "a whole number could be either: %.1f", pct);
      CHECK(pedal_percent(12.5, 1200, &pct) && pct == 12.5 && exists("state/pedal_scale"), "a fraction: percent, %.1f", pct);
      CHECK(pedal_percent(100, 1300, &pct) && pct == 100, "on the floor: %.1f", pct);
      CHECK(pedal_percent(140, 1400, &pct) && pct == 100, "once known it stays: %.1f", pct);
      pedal_told(told, sizeof told); CHECK(!strcmp(told, "140.0 most 140.0 of 100"), "for the report: %s", told);
      pedal_load(); CHECK(pedal_percent(51, 1500, &pct) && pct == 51, "known from the last drive: %.1f", pct);
      gone("state/pedal_scale"); pedal_load();
      pedal_percent(0, 1000, &pct);
      CHECK(pedal_percent(140, 1100, &pct) && pct == 100 && !exists("state/pedal_scale"), "one number over 100 could be a stray: %.1f", pct);
      pedal_percent(140, 1200, &pct); CHECK(!exists("state/pedal_scale"), "the same one again");
      CHECK(pedal_percent(153, 1300, &pct) && pct == 60 && exists("state/pedal_scale"), "two of them: 0 to 255, %.1f", pct);
      pedal_load(); CHECK(pedal_percent(51, 1400, &pct) && pct == 20, "0 to 255 known from the last drive: %.1f", pct);
      put("state/pedal_scale", "7\n"); pedal_load(); CHECK(pedal_percent(51, 1500, &pct) && pct == 51, "a damaged file: %.1f", pct);
      gone("state/pedal_scale"); pedal_load();
      int used = 0;
      for (int t = 0; t < 60000; t += 100) used += pedal_percent(255, 1000 + t, &pct);
      CHECK(!used, "a car that always says 255 has no pedal to show: used %d times", used);
      CHECK(pedal_percent(0, 70000, &pct) && pedal_percent(255, 70100, &pct) && pct == 100, "one that moves after all: %.1f", pct);
      CHECK(pedal_percent(255, 89000, &pct) && !pedal_percent(255, 90100, &pct), "nobody holds it down for over 20 s");
      gone("state/pedal_scale"); pedal_load();
      CHECK(parse_pedal_reply("pedal.accel 12.6\n", &pct) && pct == 12.6 && !parse_pedal_reply("pedal.accel -\n", &pct) && !parse_pedal_reply("refused\n", &pct),
            "the reply: %.1f", pct); }

    /* ---------- the pedal as the light shows it: a push at once, letting go as a fade ---------- */
    for (int calm = 0; calm < 2; calm++) {
        gauge_forget();
        CHECK(pedal_shown(0, 1000, calm) == 0 && pedal_shown(50, 1100, calm) == 50, "a push isn't shown at once");
        double was = 50;
        int half = 0;
        for (int t = 1200; t < 5000; t += 100) {
            double x = pedal_shown(0, t, calm);
            CHECK(x <= was && x >= 0, "letting go, %d ms: %.1f after %.1f", t - 1100, x, was);
            if (!half && x <= 25) half = t - 1100;
            was = x;
        }
        CHECK(was == 0 && half >= (calm ? 300 : 100) && half <= (calm ? 500 : 300), "%s: half way after %d ms, in the end %.2f", calm ? "driving" : "parked", half, was);
        CHECK(pedal_shown(3, 5000, calm) < 3, "a trembling foot isn't smoothed");
    }
    gauge_forget();

    /* ---------- counter steps and speed replies ---------- */
    CHECK(regen_step(100, 130) == 30 && regen_step(900, 12) == 12 && regen_step(5, 5000) == 0, "regeneration counter steps");
    CHECK(net_step(269, 253) == -16 && net_step(100, 130) == 30 && net_step(300, 5000) == 0 && net_step(900, 12) == 0, "net counter steps");
    double kmh = -1;
    CHECK(parse_speed_reply("speed 34.5\n", &kmh) && kmh == 34.5, "speed 34.5");
    CHECK(parse_speed_reply("speed 0\n", &kmh) && kmh == 0, "speed 0");
    CHECK(!parse_speed_reply("speed -\n", &kmh) && !parse_speed_reply("refused\n", &kmh), "speed - and refused: none");

    /* ---------- the saved copy of the owner's light ---------- */
    Owner o; int dirty;
    put("state/user_light", "not a light\n");
    CHECK(!saved(&o, &dirty), "unreadable text loaded");
    Owner w = { .valid = 1, .r = 16, .g = 32, .b = 239, .bright = 11, .drive = 1, .dim = 1 };
    saved_write(&w, 1);
    CHECK(saved(&o, &dirty) && o.r == 16 && o.g == 32 && o.b == 239 && o.bright == 11 && o.drive == 1 && dirty == 1,
          "in use: %d %d %d %d %d dirty %d", o.r, o.g, o.b, o.bright, o.drive, dirty);
    lamp_mode("ok"); lamp_set(255, 68, 35, 2, 1, 1);
    base.valid = 0; snapshot_base();
    CHECK(base.valid && base.r == 16 && base.bright == 11, "a snapshot while the file says in use keeps the file's light: %d %d", base.r, base.bright);
    saved_write(&w, 0);
    CHECK(saved(&o, &dirty) && dirty == 0, "clean: %d", dirty);
    w.dim = 2; saved_write(&w, 0);
    CHECK(saved(&o, &dirty) && o.dim == 2, "dim 2: %d", o.dim);
    put("state/user_light", "16 32 239 11 1 0\n");
    CHECK(saved(&o, &dirty) && o.dim == -1, "six fields (0.7.x): dim %d", o.dim);
    put("state/user_light", "16 32 239 11 1 1 2\n");
    CHECK(saved(&o, &dirty) && dirty == 1 && o.dim == 2 && !o.low.valid, "seven fields (beta 2): dim %d, a lower light %d", o.dim, o.low.valid);
    w.low = (Lower){ 1, 2, 1, 320, 28, 239 }; saved_write(&w, 1);
    CHECK(saved(&o, &dirty) && dirty == 1 && o.dim == 2 && o.low.valid && o.low.colours == 2 && o.low.speed == 1 && o.low.r == 320 && o.low.b == 239,
          "with a lower light: %d, %d %d", o.low.valid, o.low.colours, o.low.r);
    { int f[7]; char was[100]; slurp("state/user_light", was, sizeof was);
      CHECK(sscanf(was, "%d %d %d %d %d %d %d", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6]) == 7 && f[2] == 239 && f[5] == 1 && f[6] == 2,
            "an older version can't read the file: %s", was); }
    w.low.valid = 0;

    /* ---------- the lamp test, through the request file ---------- */
    put("hmgapi/installed.txt", "version 1.0.2\n");
    folder("hmgapi/mods/auto-dst"); folder("hmgapi/mods/ambient-plus");
    static const struct { const char *mode; int dm; const char *c, *b; int reply, restored; } lt[] = {
        { "ok", 1, "3/3", "3/3", 1, 1 }, { "ok", 2, "3/3", "3/3", 1, 1 }, { "ignore_colour", 1, "0/3", "3/3", 1, 1 },
        { "ignore_bright", 1, "3/3", "1/3", 1, 1 }, { "silent", 1, "0/3", "0/3", 0, 0 }, { "missing", 1, "0/3", "0/3", 0, 0 },
    };
    for (unsigned i = 0; i < sizeof lt / sizeof lt[0]; i++) {
        fresh(lt[i].mode, 255, 68, 35, 2, lt[i].dm, 1);
        put("diag/request", "test");
        CHECK(diag_poll() == 1 && !exists("diag/request"), "%s: the request seen and removed", lt[i].mode);
        lamp_test_run();
        CHECK(diag_poll() == 0, "%s: nothing waiting after the run", lt[i].mode);
        char r[2048];
        slurp("diag/result", r, sizeof r);
        char want[8];
        snprintf(want, sizeof want, "%d", lt[i].reply);
        CHECK(result_is(r, "stage", "done") && result_is(r, "c", lt[i].c) && result_is(r, "b", lt[i].b) && result_is(r, "reply", want),
              "%s (drive mode %d): result\n%s", lt[i].mode, lt[i].dm, r);
        snprintf(want, sizeof want, "%d", lt[i].restored);
        CHECK(result_is(r, "restored", want), "%s: restored, not %s:\n%s", lt[i].mode, want, r);
        if (lt[i].restored)
            CHECK(lamp_is(255, 68, 35, 2, lt[i].dm, 1), "%s (drive mode %d): the lamp ends as it started", lt[i].mode, lt[i].dm);
        if (lt[i].reply) CHECK(saved(&o, &dirty) && dirty == 0, "%s: the saved light ends clean", lt[i].mode);
        if (i == 0)
            CHECK(result_is(r, "hmg", "1.0.2") && result_is(r, "mods", "auto-dst") && result_is(r, "product", "value-of-ro.build.product")
                  && result_is(r, "svc", "00000000") && result_is(r, "user", "255,68,35,2,1"), "ok: the car's keys:\n%s", r);
        if (!strcmp(lt[i].mode, "missing")) CHECK(result_is(r, "svc", "missing"), "missing: svc=missing:\n%s", r);
        /* the other make's colours: only for a lamp that answers and takes none of the first */
        int other = !strcmp(lt[i].mode, "ignore_colour");
        CHECK(result_is(r, "wheel", "kia") && (strstr(r, "\nc2=") != NULL) == other && (!other || result_is(r, "c2", "0/3")),
              "%s: the other wheel tried: %d, not %d:\n%s", lt[i].mode, !other, other, r);
        CHECK(!strcmp(active_palette, "kia"), "%s: the wheel in use after the test: %s", lt[i].mode, active_palette);
    }
    {   /* a car that takes Hyundai's colours, taken for a Kia; its own colour is on neither wheel */
        char takes[200] = "", r[2048];
        wheel_use(1);
        static const int three[3] = { 22, 44, 0 };
        for (int i = 0; i < 3; i++) {
            size_t n = strlen(takes);
            snprintf(takes + n, sizeof takes - n, "%d %d %d\n", WR[three[i]], WG[three[i]], WB[three[i]]);
        }
        wheel_use(0);
        strcat(takes, "1 2 3\n");
        put("lamp/takes", takes);
        put("lamp/hev", "44 1\n12 2\n1 2\n2 26\n71 200\n72 100\n");
        put("asound/card0/pcm0p/sub0/status", "closed\n");
        put("asound/card0/pcm2p/sub0/status", "closed\n");
        put("asound/card0/pcm5p/sub0/status", "state: RUNNING\n");
        put("asound/card0/pcm5p/sub0/hw_params", "access: RW\nrate: 44100 (44100/1)\n");
        fresh("takes", 1, 2, 3, 6, 1, 1);
        put("diag/request", "test");
        CHECK(diag_poll() == 1, "other colours: the request seen");
        lamp_test_run();
        slurp("diag/result", r, sizeof r);
        CHECK(result_is(r, "c", "0/3") && result_is(r, "wheel", "kia") && result_is(r, "wheel2", "hyundai") && result_is(r, "c2", "3/3")
              && result_is(r, "b", "3/3") && result_is(r, "restored", "1"), "a car with Hyundai's colours, taken for a Kia:\n%s", r);
        CHECK(lamp_is(1, 2, 3, 6, 1, 1) && !strcmp(active_palette, "kia"), "other colours: the lamp and the wheel end as they started");
        CHECK(result_is(r, "ev", "6/9") && result_is(r, "evs", "44:1 12:2 1:2 2:26 71:200 72:100 89:- 90:- 66:-"), "the motor readings:\n%s", r);
        CHECK(result_is(r, "speed", "none (no answer)") && result_is(r, "park", "none (no answer)"), "no speed, no Park:\n%s", r);
        CHECK(result_is(r, "play", "0:5@44100") && result_is(r, "links", "3") && result_is(r, "listen", "0:2"), "the sound links:\n%s", r);
        CHECK(strlen(r) < 1500, "the result is near its 2 KB: %zu", strlen(r));
        char q[200];
        at(q, sizeof q, "asound"); strcpy(P.asound, "/nowhere");
        char pl[64];
        CHECK(sound_links(pl, sizeof pl) == 0 && !pl[0], "no sound links: %s", pl);
        snprintf(P.asound, sizeof P.asound, "%s", q);
        put("lamp/hev", "");
    }
    lamp_mode("ok");

    /* ---------- the trip, from a pretend EV service ---------- */
    char b[2048], bt[64];
    long odo, mot, gen;
    double v = 0;
    put("boot_id", "boot-1\n"); gone("state/trip");
    trip_scale = 100;
    trip_load();
    put("lamp/hev", "12 2\n31 1000\n66 0\n71 200\n72 100\n89 300\n90 10\n1 2\n2 26\n");
    energy_sample(1);
    CHECK(avg_eff(&v, 0) && fabs(v - 2.6) < 1e-9, "the car's average: %f", v);
    CHECK(trip_eff(&v, 0) != 1, "the trip has a value with no distance");
    put("lamp/hev", "12 2\n31 1010\n66 0\n71 500\n72 300\n89 300\n90 10\n1 2\n2 26\n");
    energy_sample(1);
    put("lamp/hev", "12 2\n31 1020\n66 0\n71 400\n72 300\n89 400\n90 10\n1 2\n2 26\n");
    energy_sample(1);
    trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld %ld", bt, &odo, &mot, &gen) == 4 && odo == 1000 && mot == 400 && gen == 100, "trip: %s", b);
    CHECK(trip_eff(&v, 0) == 1 && fabs(v - (2.0 / KMH_PER_MPH) / 0.4) < 0.01, "2.0 km on 0.4 kWh: %.3f mi/kWh", v);
    CHECK(trip_eff(&v, 1) == 1 && fabs(v - 5.0) < 0.01, "2.0 km on 0.4 kWh: %.3f km/kWh", v);
    trip_scale = 250;
    CHECK(trip_eff(&v, 1) == 1 && fabs(v - 2.0) < 0.01, "trip_scale 250: %.3f km/kWh", v);
    trip_scale = 100;
    /* a service restart, same boot: the trip carries on */
    trip_load(); trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld %ld", bt, &odo, &mot, &gen) == 4 && !strcmp(bt, "boot-1") && odo == 1000 && mot == 400 && gen == 100,
          "after a restart: %s", b);
    /* READY off, then on: a new trip; the second it switched on counts to the new one */
    put("lamp/hev", "44 0\n12 2\n31 1030\n71 400\n72 300\n89 400\n90 10\n");
    energy_sample(1); trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld", bt, &odo, &mot) == 3 && mot == 400, "not READY: motor stays 400: %s", b);
    put("lamp/hev", "44 1\n12 2\n31 1030\n71 410\n72 300\n89 400\n90 10\n");
    energy_sample(1); trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld", bt, &odo, &mot) == 3 && mot == 10 && odo == 1030, "READY again: a new trip: %s", b);
    put("lamp/hev", "44 1\n12 2\n31 1040\n71 450\n72 300\n89 400\n90 10\n");
    energy_sample(1);
    trip_scale = 1000;      /* 50 Wh: 0.5 kWh at this scale, so 10 tenths give 2.0 km/kWh */
    CHECK(trip_eff(&v, 1) == 1 && fabs(v - 2.0) < 0.01, "the new trip's distance is 10 tenths: %.3f km/kWh", v);
    trip_scale = 100;
    trip_save(); trip_load(); trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld", bt, &odo, &mot) == 3 && mot == 50 && odo == 1030, "the new trip after a restart: %s", b);
    /* a new boot: a new trip */
    put("boot_id", "boot-2\n");
    trip_load(); trip_save();
    slurp("state/trip", b, sizeof b);
    CHECK(sscanf(b, "%63s %ld %ld", bt, &odo, &mot) == 3 && !strcmp(bt, "boot-2") && mot == 0 && odo == -1, "new boot: %s", b);
    put("lamp/hev", "1 2\n2 1023\n");
    energy_sample(1);
    CHECK(trip_eff(&v, 0) != 1 && !avg_eff(&v, 0), "the motors don't answer, the average reads 1023: no values");
    { struct stat st; char p[400]; at(p, sizeof p, "state/energy.log");
      CHECK(!stat(p, &st) && st.st_size > 0, "the energy log has the moving samples"); }
    /* the calibration drive: 51 tenths, 484 Wh motor, 219 Wh climate, the default scale: the cluster's 2.85 mi/kWh */
    trip_scale = 185;
    put("boot_id", "boot-cal\n");
    put("state/trip", "boot-cal 847632 484 0 219\n");
    trip_load();
    put("lamp/hev", "31 847683\n");
    energy_sample(1);
    CHECK(trip_eff(&v, 0) == 1 && fabs(v - 2.85) < 0.05, "the calibration drive: %.3f mi/kWh", v);

    /* ---------- the drive history ---------- */
    put("boot_id", "boot-3\n"); gone("state/trip"); gone("pub/drive_0.csv"); gone("pub/drive_1.csv");
    trip_load(); history_reset();
    put("lamp/hev", "44 0\n12 2\n31 2000\n71 100\n72 100\n89 0\n90 0\n1 2\n2 30\n");
    energy_sample(1); history_tick(); history_flush();
    CHECK(!exists("pub/drive_0.csv"), "not READY: a history file was written");
    put("lamp/hev", "44 1\n12 2\n31 2000\n71 100\n72 100\n89 0\n90 0\n1 2\n2 30\n");
    energy_sample(1);
    for (int i = 0; i < 70; i++) history_tick();
    int sv[2];
    must(socketpair(AF_UNIX, SOCK_STREAM, 0, sv) == 0, "socketpair");
    history_hello(sv[0]);
    char hb[16384];
    ssize_t hn = recv(sv[1], hb, sizeof hb - 1, MSG_DONTWAIT);
    hb[hn > 0 ? hn : 0] = 0;
    int hl = 0;
    for (char *p = hb; (p = strstr(p, "\nhist ")); p++) hl++;
    CHECK(!strncmp(hb, "histdrive ", 10) && hl > 0 && hl < 70, "a client gets the drive's start and %d rows not yet on disk", hl);
    close(sv[0]); close(sv[1]);
    history_flush();
    slurp("pub/drive_0.csv", b, sizeof b);
    CHECK(rows_in("pub/drive_0.csv") == 70, "70 rows: %d", rows_in("pub/drive_0.csv"));
    CHECK(!strncmp(b, "# drive boot-3 2000 ", 20), "header: %.40s", b);
    { char *row = strchr(b, '\n'), sp[16] = "", pw[16] = "", tr[16] = "", av[16] = "", ft[16] = ""; long long ts;
      CHECK(row && sscanf(row + 1, "%lld %15s %15s %15s %15s %15s", &ts, sp, pw, tr, av, ft) == 6 && !strcmp(sp, "-") && !strcmp(tr, "-")
            && !strcmp(av, "3.00") && !strcmp(ft, "-"), "first row: %.60s", row ? row + 1 : "none"); }
    history_reset(); history_tick(); history_flush();
    CHECK(rows_in("pub/drive_0.csv") == 71 && !exists("pub/drive_1.csv"), "a service restart in the same drive: %d rows",
          rows_in("pub/drive_0.csv"));
    put("boot_id", "boot-4\n"); trip_load(); energy_sample(1);
    for (int i = 0; i < 5; i++) history_tick();
    history_flush();
    CHECK(rows_in("pub/drive_0.csv") == 5 && rows_in("pub/drive_1.csv") == 71, "the next drive: %d and %d rows",
          rows_in("pub/drive_0.csv"), rows_in("pub/drive_1.csv"));
    put("boot_id", "boot-5\n"); trip_load(); energy_sample(1);
    for (int i = 0; i < 3; i++) history_tick();
    history_flush();
    CHECK(rows_in("pub/drive_0.csv") == 3 && rows_in("pub/drive_1.csv") == 71, "a drive too short to keep: %d and %d rows",
          rows_in("pub/drive_0.csv"), rows_in("pub/drive_1.csv"));
    put("lamp/hev", "");

    /* ---------- the gauges' brightness and dimmed in the dark ---------- */
    fresh("ok", 255, 68, 35, 4, 1, 2);
    snprintf(C.mode, sizeof C.mode, "speed");
    snapshot_base();
    CHECK(base.valid && base.dim == 2 && base.bright == 4, "snapshot: dim %d, level %d", base.dim, base.bright);
    take_over_lamp(0);
    snprintf(C.gauge_brightness, sizeof C.gauge_brightness, "7"); C.gauge_dim = 0; gauge_brightness_apply();
    { Lamp l = lamp_now(); CHECK(l.br == 8 && l.dim == 1, "gauge brightness 7, dim off: raw %d, dim %d", l.br, l.dim); }
    C.gauge_dim = 1; gauge_brightness_apply();
    { Lamp l = lamp_now(); CHECK(l.br == 8 && l.dim == 2, "gauge dim on: raw %d, dim %d", l.br, l.dim); }
    snprintf(C.gauge_brightness, sizeof C.gauge_brightness, "3"); C.gauge_dim = 0; gauge_brightness_apply();
    restore_base();
    { Lamp l = lamp_now(); CHECK(l.br == 4 && l.dim == 2, "the owner's light back: raw %d, dim %d", l.br, l.dim); }
    snprintf(C.gauge_brightness, sizeof C.gauge_brightness, "own");

    /* ---------- Frequencies at a fixed level ---------- */
    put("fixed/mode", "spectrum\n"); put("fixed/brightness_fixed", "1\n"); put("fixed/gauge_brightness", "6\n");
    put("fixed/gauge_dim", "1\n"); put("fixed/flash_on_beat", "1\n");
    char fixed[300];
    at(fixed, sizeof fixed, "fixed");
    settings_load(fixed);
    CHECK(C.brightness_fixed && C.bright_min == 6 && C.bright_max == 6 && !C.flash_on_beat, "fixed: %d, %d-%d, flash %d",
          C.brightness_fixed, C.bright_min, C.bright_max, C.flash_on_beat);
    CHECK(!strcmp(P.service, ours), "loading settings moved the program paths");
    fresh("ok", 255, 68, 35, 4, 1, 1);
    snapshot_base(); take_over_lamp(0); music_dim();
    CHECK(lamp_now().dim == 2, "music dim step: dim %d", lamp_now().dim);
    restore_base();
    { Lamp l = lamp_now(); CHECK(l.dim == 1 && l.br == 4, "put back: dim %d, raw %d", l.dim, l.br); }
    put("fixed/mode", "beat\n"); put("fixed/brightness_fixed", "0\n");
    settings_load(fixed);
    CHECK(!C.brightness_fixed && C.flash_on_beat, "beat, not fixed: fixed %d, flash %d", C.brightness_fixed, C.flash_on_beat);
    settings_load(settings_dir);
    snprintf(C.palette, sizeof C.palette, "kia"); wheel_use(0);

    /* ---------- Drive Mode Pulse's link ---------- */
    fresh("ok", 255, 68, 35, 2, 1, 1);
    snprintf(C.mode, sizeof C.mode, "pulse"); C.pulse_color = -2; C.override_drive_mode = 1;
    snapshot_base(); take_over_lamp(0);
    CHECK(lamp_now().dm == 2, "Pulse in the drive-mode colour: link on (%d)", lamp_now().dm);
    C.pulse_color = 10; link_sync();
    CHECK(lamp_now().dm == 1, "a picked colour: link off (%d)", lamp_now().dm);
    C.pulse_color = -2; link_sync(); restore_base();
    CHECK(lamp_now().dm == 1, "the owner's drive mode back (%d)", lamp_now().dm);

    /* ---------- choosing the drive-mode colour with no music ---------- */
    fresh("ok", 255, 68, 35, 2, 1, 1);
    pulse_applied = -1; C.enabled = 1; C.pulse_color = -2; C.pulse_set_car = 0;
    pulse_car_apply(0);
    CHECK(lamp_now().dm == 2, "the drive-mode colour at once (%d)", lamp_now().dm);
    CHECK(saved(&o, &dirty) && o.drive == 2 && dirty == 0 && pulse_applied == -2, "saved: drive %d, dirty %d, applied %d", o.drive,
          dirty, pulse_applied);
    C.pulse_color = 30;
    pulse_car_apply(0);
    CHECK(lamp_now().dm == 1 && saved(&o, &dirty) && o.drive == 1, "a picked colour: link %d, saved %d", lamp_now().dm, o.drive);

    /* ---------- "also set as the car's colour" ---------- */
    fresh("ok", 255, 68, 35, 4, 2, 1);
    pulse_applied = -1; C.pulse_color = 44; C.pulse_set_car = 1;
    pulse_car_apply(0);
    { Lamp l = lamp_now(); CHECK(lamp_shows(44) && l.br == 4 && l.dm == 1, "colour 44 is the car's: %d %d %d raw %d drive %d", l.r, l.g, l.b, l.br, l.dm); }
    CHECK(saved(&o, &dirty) && o.r == WR[44] && o.g == WG[44] && o.b == WB[44] && o.drive == 1 && dirty == 0, "saved: %d %d %d drive %d dirty %d",
          o.r, o.g, o.b, o.drive, dirty);
    { char uc[80], want[80]; slurp("pub/user_color", uc, sizeof uc); snprintf(want, sizeof want, "%d %d %d 1\n", WR[44], WG[44], WB[44]);
      CHECK(!strcmp(uc, want), "user_color: %s", uc); }
    CHECK(pulse_applied == 44, "applied %d", pulse_applied);
    lamp_set(1, 2, 3, 4, 2, 1);
    pulse_car_apply(0);
    CHECK(lamp_is(1, 2, 3, 4, 2, 1), "done once: a second apply sent something");
    C.pulse_set_car = 0;
    pulse_car_apply(0);
    CHECK(pulse_applied == -3, "set-as-car off: applied %d", pulse_applied);

    /* ---------- the light from before Ambient+ ---------- */
    fresh("ok", 255, 68, 35, 7, 2, 2);
    gone("state/original_light"); pulse_applied = -1;
    original_record();
    slurp("state/original_light", b, sizeof b);
    CHECK(!strcmp(b, "255 68 35 7 2 0 2\n"), "recorded: %s", b);
    lamp_set(1, 2, 3, 3, 1, 1);
    original_record();
    slurp("state/original_light", b, sizeof b);
    CHECK(!strcmp(b, "255 68 35 7 2 0 2\n"), "recorded again: replaced (%s)", b);
    original_restore();
    CHECK(lamp_is(255, 68, 35, 7, 2, 2) && !exists("state/original_light"), "put back, and the file gone");
    original_record();
    C.pulse_color = 44; C.pulse_set_car = 1;
    pulse_car_apply(0);
    { int rr, gg, bb, br, dm; slurp("state/original_light", b, sizeof b);
      CHECK(sscanf(b, "%d %d %d %d %d", &rr, &gg, &bb, &br, &dm) == 5 && rr == WR[44] && gg == WG[44] && bb == WB[44] && br == 7 && dm == 1,
            "Pulse's car colour in the light from before: %s", b); }
    lamp_set(9, 9, 9, 2, 2, 1);
    original_restore();
    { Lamp l = lamp_now(); CHECK(lamp_shows(44) && l.br == 7 && l.dm == 1, "put back: colour 44, raw %d, drive %d", l.br, l.dm); }
    C.enabled = 0; C.pulse_color = -2;
    pulse_car_apply(0);
    CHECK(lamp_now().dm == 1, "switched off: the lamp left alone (%d)", lamp_now().dm);
    C.enabled = 1; C.pulse_set_car = 0; pulse_applied = -1;
    snprintf(C.mode, sizeof C.mode, "spectrum");

    /* ---------- the in-song lamp check (a child process; the test waits for its answer) ---------- */
    long c0[4];
    fresh("ignore_colour", 255, 68, 35, 2, 1, 1);
    snapshot_base(); take_over_lamp(1);
    light_rgb(16, 67, 244, 1); light_bright_raw(9, 1);
    lamp_set(255, 68, 35, 2, 1, 1);         /* the lamp still shows the owner's light */
    memcpy(c0, stats.chk, sizeof c0);
    check_tick();
    for (int i = 0; i < 500 && !memcmp(c0, stats.chk, sizeof c0); i++) { usleep(10000); reap(); }
    CHECK(stats.chk[2] == c0[2] + 1 && stats.chk[3] == c0[3] + 1 && stats.chk[0] == c0[0], "colour and brightness stuck: %ld %ld %ld %ld",
          stats.chk[0] - c0[0], stats.chk[1] - c0[1], stats.chk[2] - c0[2], stats.chk[3] - c0[3]);
    take_over_lamp(1);
    light_rgb(16, 67, 244, 1); light_bright_raw(9, 1);
    lamp_set(16, 67, 244, 9, 1, 1);
    memcpy(c0, stats.chk, sizeof c0);
    check_tick();
    for (int i = 0; i < 500 && !memcmp(c0, stats.chk, sizeof c0); i++) { usleep(10000); reap(); }
    CHECK(stats.chk[0] == c0[0] + 1, "the lamp shows what was sent: ok");
    lamp_mode("silent");
    take_over_lamp(1);
    light_rgb(16, 67, 244, 1);
    { LampStatus s; lamp_status_last(&s); }   /* as at takeover: what's in the log now doesn't count */
    memcpy(c0, stats.chk, sizeof c0);
    check_tick();
    for (int i = 0; i < 500 && !memcmp(c0, stats.chk, sizeof c0); i++) { usleep(10000); reap(); }
    CHECK(stats.chk[1] == c0[1] + 1, "a silent lamp: no reply");
    check_cancel(); lamp_mode("ok"); restore_base(); base.valid = 0;
    P.check_ms = 5000;                      /* as on the car: no check child in the cases below */

    /* ---------- saving the report ---------- */
    folder("usb0");
    at(P.usb[0], sizeof P.usb[0], "usb0");
    P.usb_any_dir = 1;
    put("settings/mode", "beat\n"); put("settings/auto_lead_ms", "60\nmore\n"); put("settings/.hidden", "1\n"); put("settings/Not A Setting", "1\n");
    put("outside", "a secret\n");
    { char out[400], in[400]; at(out, sizeof out, "outside"); at(in, sizeof in, "settings/linked"); must(!symlink(out, in), "symlink"); }
    put("hmgapi/mods/auto-dst/mod.json", "{\n  \"id\": \"auto-dst\",\n  \"hmgapi\": \">=1.0.0\", \"version\": \"1.4.2\"\n}\n");
    put("hmgapi/logs/hmgapi/log.log.1", "12-20 I/HMG-API( 1): [ambient-plus] album art: from the older file\n");
    put("hmgapi/logs/hmgapi/log.log", "12-21 I/HMG-API( 1): [other-mod] not ours\n12-21 I/HMG-API( 1): [ambient-plus] album art: listening\n");
    put("diag/crash", "2026-12-23 10:00:00, version x\njava.lang.NullPointerException\n\tat a.b\n\033[31m");
    put("diag/request", "save colour=no bright=../../etc");
    CHECK(diag_poll() == 0, "a save request isn't a test");
    slurp("diag/result", b, sizeof b);
    CHECK(result_is(b, "stage", "saved") && result_is(b, "seen", "no/unknown") && strstr(b, "Ambient+ reports/ambient-plus-report-"),
          "saved:\n%s", b);
    {
        static char rt[200000];
        slurp("pub/report.txt", rt, sizeof rt);
        CHECK(!strncmp(rt, "Ambient+ report\n", 16), "report.txt: %.40s", rt);
        CHECK(strstr(rt, "\nmode=beat\n") && strstr(rt, "\nauto_lead_ms=60\nfast_changes=1\nfast_rate=25\nlinked=?\nmode="), "the settings in the report: %.1500s", rt);
        CHECK(!strstr(rt, "Not A Setting") && !strstr(rt, "hidden") && !strstr(rt, "a secret"), "something that isn't a setting in the report");
        CHECK(strstr(rt, "\nauto-dst 1.4.2\n") && strstr(rt, "\nambient-plus ?\n"), "the mods' versions");
        CHECK(strstr(rt, "from the older file") && strstr(rt, "album art: listening") && !strstr(rt, "not ours"), "HMG-API's log");
        CHECK(strstr(rt, "NullPointerException\n\tat a.b\n") && !strchr(rt, '\033'), "the app's crash");
        CHECK(strstr(rt, "\nspeed=") && strstr(rt, "\npedal=none\n") && strstr(rt, "\nlimit=none (no answer)\n") && strstr(rt, "\nplay=") && strstr(rt, "\n--- log ---\n"), "the readings and the log");
        const char *keep = getenv("AP_KEEP_REPORT");    /* to look at one */
        if (keep) { FILE *f = fopen(keep, "w"); if (f) { fputs(rt, f); fclose(f); } }
        gone("settings/linked"); gone("settings/.hidden"); gone("settings/Not A Setting"); gone("settings/mode"); gone("settings/auto_lead_ms");
        gone("diag/crash");
    }
    P.usb_any_dir = 0;
    folder("usb1");
    at(P.usb[0], sizeof P.usb[0], "usb1");
    put("diag/request", "save colour=yes bright=yes");
    diag_poll();
    slurp("diag/result", b, sizeof b);
    CHECK(result_is(b, "usb", "none"), "an empty folder isn't a stick:\n%s", b);
    put("outside", "keep\n");
    { char out[400], tmp[400]; at(out, sizeof out, "outside"); at(tmp, sizeof tmp, "diag/.result.tmp");
      unlink(tmp); must(!symlink(out, tmp), "symlink"); }
    put("diag/request", "save colour=yes bright=no");
    diag_poll();
    slurp("outside", b, sizeof b);
    CHECK(!strcmp(b, "keep\n"), "the result followed a link: %s", b);
    P.usb[0][0] = 0;

    /* ---------- effects: what each shows when ---------- */
    int idx, lv, nx;
    nx = effect_frame("alternate", 5, 40, 1, 10, 10, 0, &idx, &lv);
    CHECK(idx == 5 && lv == 10 && nx <= 500, "alternate at 0: %d %d %d", idx, lv, nx);
    effect_frame("alternate", 5, 40, 1, 10, 10, 3000, &idx, &lv); CHECK(idx == 40, "alternate at 3 s: %d", idx);
    effect_frame("alternate", 5, 40, 1, 10, 10, 6000, &idx, &lv); CHECK(idx == 5, "alternate at 6 s: %d", idx);
    effect_frame("alternate", 5, -1, 1, 10, 10, 3000, &idx, &lv); CHECK(idx == 5, "alternate, one colour, at 3 s: %d", idx);
    nx = effect_frame("solid", 7, 40, 2, 3, 9, 12345, &idx, &lv);
    CHECK(idx == 7 && lv == 9 && nx == 500, "solid: %d %d %d", idx, lv, nx);
    effect_frame("breathe", 5, 40, 1, 2, 10, 0, &idx, &lv); CHECK(lv == 2 && idx == 5, "breathe at 0: %d %d", idx, lv);
    effect_frame("breathe", 5, 40, 1, 2, 10, 2500, &idx, &lv); CHECK(lv == 10 && idx == 5, "breathe half way: %d %d", idx, lv);
    effect_frame("breathe", 5, 40, 1, 2, 10, 5000, &idx, &lv); CHECK(lv == 2 && idx == 40, "breathe swapped at the dimmest: %d %d", idx, lv);
    effect_frame("breathe", 5, -1, 1, 2, 10, 5000, &idx, &lv); CHECK(idx == 5, "breathe, one colour: %d", idx);
    { int seen[64] = { 0 };
      for (int t = 0; t <= 45000; t += 50) { effect_frame("rainbow", 5, -1, 1, 10, 10, t, &idx, &lv); seen[idx]++; }
      for (int i = 0; i < 64; i++) CHECK(wheel_pale(i) ? !seen[i] : seen[i] > 0, "rainbow: colour %d seen %d times (pale %d)", i, seen[i], wheel_pale(i)); }
    /* Christmas's fairy lights: red, green, gold and snow in turn, swapped in the dark, twinkling only at the fast speed */
    snprintf(C.palette, sizeof C.palette, "kia");
    wheel_use(0);
    for (int hy = 0; hy < 2; hy++) {
        wheel_use(hy);
        for (int s = 1; s <= 2; s++) {
            int was = -1, bad = 0, order = 1, top = 0, ticks = 0, n = 0;
            for (int t = 0; t < 64000; t += 250, ticks++) {
                effect_frame("christmas", 5, 40, s, 1, 10, t, &idx, &lv);
                if (idx != was) { if (lv != 1) bad++; if (idx != christmas_colour(n % 4)) order = 0; n++; was = idx; }
                if (lv == 10) top++;
                if (lv < 1 || lv > 10) bad++;
            }
            CHECK(n == 8 && order && !bad, "fairy lights, wheel %d, speed %d: %d colours in 64 s, in order %d, %d off level 1", hy, s, n, order, bad);
            CHECK(s == 1 ? top == 0 : top >= 20 && top <= 50, "fairy lights, speed %d: %d of %d ticks at full brightness", s, top, ticks);
        }
        int r = christmas_colour(0), g = christmas_colour(1);
        CHECK(WR[r] > 200 && WG[r] < 60 && WB[r] < 60 && WG[g] > 200 && WG[g] > WR[g] + 100, "wheel %d: Christmas red #%d or green #%d isn't", hy, r, g);
        effect_frame("christmas", 5, 40, 2, 7, 7, 4000, &idx, &lv);
        CHECK(lv == 7, "fairy lights with Steady brightness: level %d, not 7", lv);
    }
    wheel_use(0);
    CHECK(effect_period_ms("alternate", 2) == 2400 && effect_period_ms("rainbow", 0) == 90000, "periods");
    static const char *effects[] = { "solid", "alternate", "breathe", "rainbow", "christmas" };
    for (int e = 0; e < 5; e++) for (int s = 0; s <= 2; s++) {
        long long bt_[2000], ct[2000]; int nb = 0, nc = 0, pidx = -1, plv = -1, bad_swap = 0;
        for (long long t = 0; t < 120000;) {
            int n = effect_frame(effects[e], 5, 40, s, 1, 10, t, &idx, &lv);
            if (lv != plv && nb < 2000) { bt_[nb++] = t; plv = lv; }
            if (idx != pidx && nc < 2000) { if (pidx >= 0 && !strcmp(effects[e], "breathe") && lv != 1) bad_swap = 1; ct[nc++] = t; pidx = idx; }
            t += n;
        }
        int mb = 0, mc = 0;
        for (int i = 0; i < nb; i++) { int k = 0; for (int j = 0; j <= i; j++) if (bt_[i] - bt_[j] < 1000) k++; if (k > mb) mb = k; }
        for (int i = 0; i < nc; i++) { int k = 0; for (int j = 0; j <= i; j++) if (ct[i] - ct[j] < 1000) k++; if (k > mc) mc = k; }
        CHECK(mb <= 4 && mc <= 3 && !bad_swap, "%s speed %d: %d brightness and %d colour changes in a second, swap off level 1: %d",
              effects[e], s, mb, mc, bad_swap);
    }

    /* ---------- the service's own effect loop, dry, parked: sleeps, commands a second, wake-ups ---------- */
    g_dry = 1;
    setenv("AP_PARK", "1", 1);
    C.auto_drive_calm = 1; C.gauge_dim = 0;
    for (int e = 0; e < 5; e++) for (int s = 0; s <= 2; s++) {
        effect_settings(effects[e], 5, 40, s, 1, 10);
        effect_forget();
        int active = 0, wakes = 0, lo = 1 << 30, hi = 0;
        long from = log_size();
        for (long long t = 0; t < 60000;) {
            dry_t = t;
            int z = effect_step(t, &active);
            wakes++;
            if (z < lo) lo = z;
            if (z > hi) hi = z;
            t += z;
        }
        read_sent(from);
        int most = most_in_a_second();
        CHECK(lo >= 20 && hi <= 500 && most <= 5 && wakes <= 300 && active, "%s speed %d: sleeps %d-%d ms, %d commands in a second, %d wake-ups",
              effects[e], s, lo, hi, most, wakes);
    }
    /* calmer while driving: out of Park, Alternate at speed 2 runs at speed 1 */
    for (int park = 0; park < 2; park++) {
        setenv("AP_PARK", park ? "1" : "0", 1);
        effect_settings("alternate", 12, 40, 2, 10, 10);
        effect_forget();
        int active = 0, last = -1;
        long from = log_size();
        for (long long t = 0; t <= 1500;) { dry_t = t; t += effect_step(t, &active); }
        read_sent(from);
        for (int i = 0; i < nsent; i++) if (sent[i].rgb >= 0 && sent[i].t <= 1500) last = sent[i].rgb;
        int want = park ? 40 : 12;
        CHECK(last == wheel_rgb(want), "%s at 1.5 s: colour %06x, not #%d", park ? "parked" : "driving", last, want);
    }
    g_dry = 0;

    /* ---------- an effect on the pretend lamp: Breathe, one colour, calmer while driving ---------- */
    fresh("ok", 255, 68, 35, 4, 1, 2);
    effect_settings("breathe", 12, -1, 2, 3, 9);
    C.gauge_dim = 0; C.auto_drive_calm = 1;
    effect_forget();
    { int active = 0, levels[16] = { 0 }, distinct = 0, out_of_range = 0, shown = 0;
      for (long long t = 0; t <= 6000; t += 125) {
          effect_step(t, &active);
          wait_pending();
          Lamp l = lamp_now();
          if (l.br < 4 || l.br > 10) out_of_range++;
          else if (!levels[l.br]++) distinct++;
          if (t == 500) shown = lamp_shows(12) && l.dim == 1;
      }
      CHECK(shown, "after 0.5 s: colour 12 with dim 1");
      CHECK(!out_of_range && distinct >= 6, "breathe levels 3-9: %d distinct, %d out of range", distinct, out_of_range);
      CHECK(active, "the effect isn't active"); }
    restore_base();
    CHECK(lamp_is(255, 68, 35, 4, 1, 2), "after the effect: the owner's light back");
    base.valid = 0;

    /* ---------- another lighting mod: no names, only the lamp app's ID ---------- */
    gone("pub/blocked");
    fake_now = 100000;
    CHECK(!other_lamp_mod() && !exists("pub/blocked"), "no other mod: blocked");
    put("hmgapi/mods/other-lights/mod.json", "{\"id\": \"other-lights\", \"apps\": [{\"package\": \"" APP_ID "\", \"apk\": \"a.apk\"}]}\n");
    fake_now += 1000;
    CHECK(!other_lamp_mod(), "asked again within 3 s: the earlier answer");
    fake_now += 3000;
    slurp("pub/blocked", b, sizeof b);
    CHECK(other_lamp_mod() && (slurp("pub/blocked", b, sizeof b), !strcmp(b, "other-lights\n")), "another mod with the lamp app: blocked (%s)", b);
    put("hmgapi/mods/other-lights/mod.json", "{\"provides\": {\"launcher\": [{\"package\": \"" APP_ID "\"}]}}\n");
    fake_now += 3000;
    CHECK(other_lamp_mod(), "the ID only in provides.launcher: blocked");
    put("hmgapi/mods/other-lights/mod.json", "{\"id\": \"other-lights\", \"apps\": [{\"package\": \"some.other.app\"}]}\n");
    fake_now += 3000;
    CHECK(!other_lamp_mod() && !exists("pub/blocked"), "a mod without the ID: not blocked");
    gone("hmgapi/mods/other-lights/mod.json");
    fake_now += 3000;
    CHECK(!other_lamp_mod(), "a folder with no mod.json: not blocked");
    put("hmgapi/mods/ambient-plus/mod.json", "{\"id\": \"ambient-plus\", \"apps\": [{\"package\": \"" APP_ID "\"}]}\n");
    fake_now += 3000;
    CHECK(!other_lamp_mod(), "Ambient+'s own folder: never blocked");
    put("hmgapi/mods/other-lights/mod.json", "{\"apps\": [{\"package\": \"" APP_ID "\"}]}\n");
    fake_now += 3000;
    CHECK(other_lamp_mod(), "blocked again");
    snprintf(cmd, sizeof cmd, "rm -rf '%s/hmgapi/mods/other-lights'", T);
    must(!system(cmd), cmd);
    fake_now += 3000;
    CHECK(!other_lamp_mod() && !exists("pub/blocked"), "the other mod removed: not blocked, blocked file gone");

    /* ---------- Christmas through the service: fairy lights, a song, a pause, more song cut off, off, on again, stop ---------- */
    fresh("ok", x_owner[0], x_owner[1], x_owner[2], 5, 1, 1);
    gone("state/original_light");
    put("settings/mode", "christmas\n"); put("settings/palette", "kia\n"); put("settings/idle_seconds", "1\n");
    put("settings/brightness_min", "1\n"); put("settings/brightness_max", "10\n");
    fake_now += 3000;
    long x_log = log_size();
    x_t0 = now_ms();
    P.clock = play_clock;
    alarm(30);                  /* it takes 9 s: a loop that never ends fails here instead of hanging the tests */
    CHECK(service(settings_dir, NULL) == 0, "the service didn't end well");
    alarm(0);
    P.clock = fake_clock;
    stop_flag = 0;
    static const char *x_name[] = { "before the music", "the song", "the pause", "the song resumed", "after the music", "switched off", "on again" };
    for (int i = 0; i < X_STOP; i++) {
        int lit = x_seen[i].xmas >= 2, own = x_seen[i].owner;    /* looked at once a turn of the loop: every 0.25-0.5 s without music */
        if (i == X_OFF) CHECK(own >= 1 && x_seen[i].xmas <= 1 && !x_seen[i].fairy,     /* once: the turn that switches it off */
                              "%s: the owner's light seen %d times, Christmas %d times", x_name[i], own, x_seen[i].xmas);
        else CHECK(lit, "%s: a Christmas colour seen only %d times", x_name[i], x_seen[i].xmas);
        if (i >= X_SONG && i <= X_AFTER) CHECK(!own && !x_seen[i].other, "%s: %d flashes of the owner's light, %d of another", x_name[i], own, x_seen[i].other);
    }
    CHECK(x_seen[X_BEFORE].fairy && !x_seen[X_SONG].fairy && x_seen[X_PAUSED].fairy && !x_seen[X_RESUMED].fairy && x_seen[X_AFTER].fairy
          && x_seen[X_AGAIN].fairy, "fairy lights: before %d, song %d, pause %d, resumed %d, after %d, again %d", x_seen[X_BEFORE].fairy,
          x_seen[X_SONG].fairy, x_seen[X_PAUSED].fairy, x_seen[X_RESUMED].fairy, x_seen[X_AFTER].fairy, x_seen[X_AGAIN].fairy);
    /* too short a flash to be looked at would still be logged: given back when switched off and at the stop, never between */
    CHECK(said(x_log, "the owner's light is back") == 2, "the owner's light was given back %d times, not 2", said(x_log, "the owner's light is back"));
    CHECK(said(x_log, "no music: fairy lights") == 2, "fairy lights taken from the music %d times, not twice", said(x_log, "no music: fairy lights"));
    CHECK(x_dirty == 1, "the owner's light isn't marked as covered while Christmas shows: %d", x_dirty);
    CHECK(lamp_is(x_owner[0], x_owner[1], x_owner[2], 5, 1, 1), "after the stop: the owner's light isn't back");

    if (argc < 2) {
        meter_open();
        songs_in("auto"); songs_in("beat");
        timing_in("beat"); timing_in("auto"); timing_in("rainbow");
        allowances(); fast_in_service();
    }

end:
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", T);
    if (fails) fprintf(rep, "the service's log lines are in %s\n", SAY);
    else if (system(cmd)) fprintf(rep, "  (couldn't remove %s)\n", T);
    fprintf(rep, "lamp logic tests%s%s%s%s: %d checks, %d failed\n", argc > 1 ? ", " : "", argc > 1 ? argv[1] : "", argc > 2 ? " in " : "",
            argc > 2 ? argv[2] : "", checks, fails);
    return fails ? 1 : 0;
}
