/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The lamp: commands through the resident helper (or `service call` when it isn't there), the owner's own light
 * (read back, saved crash-safe, checked, put back), the car's own settings Pulse may change, and the rate guard.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

extern char **environ;

Owner base = { .dim = -1 };
LampStats stats = { 0, 0, 0, -200, { 0, 0, 0, 0 }, 0 };
pid_t pending_pid;
int we_set_dim, we_set_link, pulse_applied = -1;
long long dry_t;

static int in_child;                    /* the lamp check's own process: no helper, no log */
static pid_t check_pid;
static long long check_at = -1;
static int music_dim_sent = -1;
static int sent_r = -1, sent_g, sent_b, sent_raw = -1;   /* since the lamp was taken over */
static int told_rgb = -1, told_level = -1;

/* ---------- child processes ---------- */
static pid_t helper_pid;
static int h_wr = -1, h_rd = -1, helper_failed;

static void helper_close(void) {
    if (h_wr >= 0) close(h_wr);
    if (h_rd >= 0) close(h_rd);
    h_wr = h_rd = -1;
    car_link_set(-1, -1);
}

static void check_result(int st);

void reap(void) {
    int st;
    pid_t p;
    while ((p = waitpid(-1, &st, WNOHANG)) > 0) {
        if (p == pending_pid) pending_pid = 0;
        else if (p == check_pid) { check_pid = 0; check_result(st); }
        else if (p == helper_pid) { helper_pid = 0; helper_close(); }
        else if (!players_reaped(p)) art_reaped(p, st);
    }
}

void wait_pending(void) {
    if (pending_pid > 0) { waitpid(pending_pid, NULL, 0); pending_pid = 0; }
}

/* ---------- the resident helper: keeps the light service's binder open, a command in well under 1 ms ---------- */
static int read_line_by(int fd, char *buf, int len, long long deadline) {
    int n = 0;
    while (n < len - 1) {
        long long left = deadline - now_ms();
        if (left <= 0) return -1;
        struct pollfd pf = { fd, POLLIN, 0 };
        int r = poll(&pf, 1, (int)left);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        char c;
        ssize_t k = read(fd, &c, 1);
        if (k < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (k <= 0) return -1;
        if (c == '\n') break;
        buf[n++] = c;
    }
    buf[n] = 0;
    return n;
}

void helper_stop(int for_good) {
    if (helper_pid > 0) { kill(helper_pid, SIGTERM); waitpid(helper_pid, NULL, 0); helper_pid = 0; }
    helper_close();
    if (for_good) helper_failed = 1;
}

static int find_apk(char *out, int len) {
    if (P.apk[0]) { snprintf(out, len, "%s", P.apk); return access(out, R_OK); }
    char dir[256];
    snprintf(dir, sizeof dir, "%s", self_exe);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    snprintf(out, len, "%s/app/AmbientPlus.apk", dir);
    if (!access(out, R_OK)) return 0;
    if (P.nemesis) return -1;       /* never another copy's */
    snprintf(out, len, "%s/mods/ambient-plus/app/AmbientPlus.apk", P.hmgapi);
    return access(out, R_OK);
}

/* A class of the app's, run by app_process (Android's Java, without an app around it). *to is its stdin, *from its
   stdout; no child started later inherits them. arg may be NULL. The lamp's helper (ask and answer, else NULL) also gets
   a second pair of pipes, as its files 3 (questions) and 4 (answers), and "ask" as its last argument. The pid;
   0 if it can't run here (no app, no app_process, no new process); -1 if there was no pipe for it just now. */
pid_t app_class_start(const char *cls, const char *arg, int *to, int *from, int *ask, int *answer) {
    char apk[300];
    if (access(P.app_process, X_OK) || find_apk(apk, sizeof apk)) return 0;
    char cache[300];
    snprintf(cache, sizeof cache, "%s/dalvik-cache/x", P.state);
    mkdir_for(cache);
    int in[2], out[2], qu[2] = { -1, -1 }, an[2] = { -1, -1 };
    if (pipe(in)) return -1;
    if (pipe(out)) { close(in[0]); close(in[1]); return -1; }
    if (ask && (pipe(qu) || pipe(an))) {
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        if (qu[0] >= 0) { close(qu[0]); close(qu[1]); }
        return -1;
    }
    pid_t p = fork();
    if (p == 0) {
        int nul = open("/dev/null", O_RDWR), q3 = -1, a4 = -1;
        if (ask) { q3 = fcntl(qu[0], F_DUPFD, 10); a4 = fcntl(an[1], F_DUPFD, 10); }   /* clear of 3 and 4 */
        dup2(in[0], 0); dup2(out[1], 1); dup2(nul, 2);
        if (ask) { dup2(q3, 3); dup2(a4, 4); }
        for (int fd = ask ? 5 : 3; fd < 1024; fd++) close(fd);
        setenv("CLASSPATH", apk, 1);
        setenv("ANDROID_DATA", P.state, 1);
        unsetenv("LD_PRELOAD");
        char *argv[] = { P.app_process, "/system/bin", (char *)cls, (char *)(arg ? arg : ask ? "" : NULL), ask ? "ask" : NULL, NULL };
        execve(argv[0], argv, environ);
        _exit(127);
    }
    close(in[0]); close(out[1]);
    if (ask) { close(qu[0]); close(an[1]); }
    if (p < 0) {
        close(in[1]); close(out[0]);
        if (ask) { close(qu[1]); close(an[0]); }
        return 0;
    }
    fcntl(in[1], F_SETFD, FD_CLOEXEC);
    fcntl(out[0], F_SETFD, FD_CLOEXEC);
    *to = in[1];
    *from = out[0];
    if (ask) {
        fcntl(qu[1], F_SETFD, FD_CLOEXEC);
        fcntl(an[0], F_SETFD, FD_CLOEXEC);
        *ask = qu[1];
        *answer = an[0];
    }
    return p;
}

#define READY_MS 2500           /* a helper started because a command is waiting gets this long */

static int helper_start(int wait_ms) {
    if (helper_pid > 0) return 0;
    if (helper_failed || g_dry || in_child) return -1;
    int to, from, ask = -1, answer = -1;
    pid_t p = app_class_start(HELPER_CLASS, C.light_service, &to, &from, &ask, &answer);
    if (p <= 0) { if (!p) helper_failed = 1; return -1; }
    helper_pid = p; h_wr = to; h_rd = from;
    car_link_set(ask, answer);
    fcntl(h_wr, F_SETFL, fcntl(h_wr, F_GETFL) | O_NONBLOCK);
    long long deadline = now_ms() + wait_ms;
    char line[128];
    for (;;) {
        if (read_line_by(h_rd, line, sizeof line, deadline) < 0) {
            kill(p, SIGKILL); waitpid(p, NULL, 0); helper_pid = 0; helper_close(); helper_failed = 1;
            say("lamp helper didn't start: commands go through service call");
            return -1;
        }
        if (strstr(line, "ready")) break;
    }
    say("lamp helper ready (pid %d)", (int)p);
    return 0;
}

/* wait_ms: how long one that has to be started gets; 0 doesn't start one, and only looks at what it said.
   On NEMESIS the helper also reads speed and Park and has the app listen for covers, so it runs whether or not a lamp
   command is due, and one that was too slow to start (the head unit is busy just after it starts) is tried again. */
void helper_keep(int wait_ms) {
    static long long next;
    static int tries;
    if (g_dry || in_child) return;
    car_link_look();
    if (!P.nemesis) return;
    if (helper_pid > 0) { tries = 0; return; }
    long long now = now_ms();
    if (!wait_ms || now < next) return;
    next = now + (tries++ < 5 ? 60000 : 600000);
    helper_failed = 0;
    helper_start(wait_ms);
}

/* key: the start of a line it says before its "ok"; the rest of that line goes to out */
int helper_ask(const char *line, int confirm, const char *key, char *out, int len) {
    if (helper_start(READY_MS)) return -1;
    ssize_t whole = (ssize_t)strlen(line);
    if (write(h_wr, line, whole) != whole) { helper_stop(0); return -1; }
    if (confirm) {
        char b[128];
        long long deadline = now_ms() + 1000;
        do {
            if (read_line_by(h_rd, b, sizeof b, deadline) < 0) { helper_stop(0); return -1; }
            if (key && !strncmp(b, key, strlen(key))) snprintf(out, len, "%s", b + strlen(key));
        } while (!strstr(b, "ok"));
    }
    return 0;
}

static int helper_send(const char *line, int confirm) { return helper_ask(line, confirm, NULL, NULL, 0); }

/* ---------- service call: the fallback ---------- */
void call_service(char **argv, int confirm) {
    wait_pending();
    pid_t p = spawn(argv, -1, NULL);
    if (p < 0) return;
    if (confirm) waitpid(p, NULL, 0);
    else pending_pid = p;
}

/* a byte[2] goes as its length, then one int holding the two bytes, high byte first in memory */
static void pack16(char *b, int len, int v) { snprintf(b, len, "%d", ((v >> 8) & 0xff) | ((v & 0xff) << 8)); }

/* to the app: what the lamp shows, once that's known */
void lamp_tell(void) {
    char b[40];
    if (told_rgb < 0) return;
    int n = snprintf(b, sizeof b, "lamp %06x %d\n", told_rgb, told_level);
    meter_broadcast(b, n);
}

static void upper_rgb(int r, int g, int b, int confirm) {
    change_note();
    if (g_dry) { say("DRY rgb %d %d %d t=%lld", r, g, b, dry_t); return; }
    reap();
    char line[64];
    snprintf(line, sizeof line, "rgb %d %d %d%s\n", r, g, b, confirm ? " sync" : "");
    if (helper_send(line, confirm)) {
        char pr[12], pg[12], pb[12];
        pack16(pr, sizeof pr, r); pack16(pg, sizeof pg, g); pack16(pb, sizeof pb, b);
        char *argv[] = { P.service, "call", C.light_service, "78", "i32", "2", "i32", pr, "i32", "2", "i32", pg,
                         "i32", "2", "i32", pb, NULL };
        call_service(argv, confirm);
    }
    stats.colours++;
    sent_r = r; sent_g = g; sent_b = b;
    told_rgb = (r & 0xff) << 16 | (g & 0xff) << 8 | (b & 0xff);
    lamp_tell();
}

void light_rgb(int r, int g, int b, int confirm) {
    upper_rgb(r, g, b, confirm);
    if (!g_dry) lower_follow(r, g, b, confirm);
}

void light_own_colour(void) {
    if (!base.valid) return;
    upper_rgb(base.r, base.g, base.b, 1);
    if (lower_is_ours()) lower_give_back(&base);
}

void light_config(int mode, int data, int confirm) {
    change_note();
    if (g_dry) { say("DRY config mode %d data %d t=%lld", mode, data, dry_t); return; }
    reap();
    char line[64];
    snprintf(line, sizeof line, "cfg %d %d%s\n", mode, data, confirm ? " sync" : "");
    if (helper_send(line, confirm)) {
        char m[12], d[12];
        snprintf(m, sizeof m, "%d", mode); snprintf(d, sizeof d, "%d", data);
        char *argv[] = { P.service, "call", C.light_service, "77", "i32", m, "i32", d, NULL };
        call_service(argv, confirm);
    }
    if (mode == 5) {
        stats.brights++;
        sent_raw = data;
        told_level = data - 1;
        lamp_tell();
    }
}

void light_bright_raw(int raw, int confirm) { light_config(5, raw, confirm); }

void forget_sent(void) { sent_r = -1; sent_raw = -1; }

/* the lamp shows the owner's own light, as far as anyone knows */
static void shows_owner(const Owner *o) {
    told_rgb = (o->r & 0xff) << 16 | (o->g & 0xff) << 8 | (o->b & 0xff);
    told_level = o->bright - 1;
    lamp_tell();
}

/* ---------- the lamp's status, from the system log ---------- */
static int whole_log;                   /* the status isn't in the system buffer on this unit: read every buffer */
static char last_stamp[20];

static void scan_line(const char *line, LampStatus *s, char *stamp) {
    const char *p = strstr(line, "SYS_SML_STATUS_M_RESP: 0x");
    if (!p) return;
    p += strlen("SYS_SML_STATUS_M_RESP: ");
    int v[9] = { 0 }, n = 0;
    while (n < 9) {
        while (*p == ' ') p++;
        if (p[0] != '0' || p[1] != 'x') break;
        char *e;
        long x = strtol(p + 2, &e, 16);
        if (e == p + 2) break;
        v[n++] = (int)(x & 0xff);
        p = e;
    }
    if (n < 7) return;
    s->found = 1;
    memcpy(s->v, v, sizeof v);
    snprintf(stamp, 19, "%.18s", line);
}

static void scan_log(int all, LampStatus *s, char *stamp) {
    char *sys[] = { P.logcat, "-b", "system", "-d", "-v", "time", "-s", "SystemService:D", NULL };
    char *full[] = { P.logcat, "-d", "-v", "time", "-s", "SystemService:D", NULL };
    int pfd[2];
    if (pipe(pfd)) return;
    pid_t p = spawn(all ? full : sys, pfd[1], NULL);
    close(pfd[1]);
    if (p < 0) { close(pfd[0]); return; }
    char buf[4096];
    int n = 0;
    for (;;) {
        ssize_t r = read(pfd[0], buf + n, sizeof buf - 1 - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (int)r;
        buf[n] = 0;
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n'))) { *nl = 0; scan_line(start, s, stamp); start = nl + 1; }
        n -= (int)(start - buf);
        memmove(buf, start, n);
        if (n == (int)sizeof buf - 1) { buf[n] = 0; scan_line(buf, s, stamp); n = 0; }
    }
    if (n) { buf[n] = 0; scan_line(buf, s, stamp); }
    close(pfd[0]);
    waitpid(p, NULL, 0);
}

int lamp_status_last(LampStatus *s) {
    memset(s, 0, sizeof *s);
    char stamp[20] = "";
    scan_log(whole_log, s, stamp);
    if (!s->found && !whole_log) {
        scan_log(1, s, stamp);
        if (s->found) {
            whole_log = 1;
            if (!in_child) say("the lamp's status isn't in the system log buffer on this unit: reading the whole log (slower)");
        }
    }
    s->fresh = s->found && strcmp(stamp, last_stamp);
    if (s->found) snprintf(last_stamp, sizeof last_stamp, "%s", stamp);
    return s->found;
}

/* ask the lamp for its status, then read the reply: 1 when a new one came */
int lamp_read(LampStatus *s) {
    if (helper_send("req sync\n", 1)) {
        char *argv[] = { P.service, "call", C.light_service, "76", NULL };
        call_service(argv, 1);
    }
    sleep_ms(P.read_wait_ms);
    return lamp_status_last(s) && s->fresh;
}

static void owner_from(const LampStatus *s, Owner *o) {
    o->valid = 1;
    o->r = s->v[0] * 256 + s->v[1]; o->g = s->v[2] * 256 + s->v[3]; o->b = s->v[4] * 256 + s->v[5];
    o->bright = s->v[6]; o->drive = s->v[8];
    o->dim = s->v[7] == 1 || s->v[7] == 2 ? s->v[7] : -1;
}

/* ---------- the saved copy of the owner's light: "r g b brightness drive_mode dirty dim" ----------
   and on a car with a lower light its "colours speed r g b". A copy from before Ambient+ knew of that light has none. */
static void state_path(char *b, int len, const char *name) { snprintf(b, len, "%s/%s", P.state, name); }

static int light_file_load(const char *name, Owner *o, int *dirty) {
    char path[300], line[160];
    state_path(path, sizeof path, name);
    if (read_first_line(path, line, sizeof line)) return -1;
    int v[12], n = sscanf(line, "%d %d %d %d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7],
                          &v[8], &v[9], &v[10], &v[11]);
    if (n < 6) return -1;
    for (int i = 0; i < 3; i++) if (v[i] < 0 || v[i] > 65535) return -1;
    if (v[3] < 0 || v[3] > 255 || v[4] < 0 || v[4] > 255) return -1;
    o->valid = 1; o->r = v[0]; o->g = v[1]; o->b = v[2]; o->bright = v[3]; o->drive = v[4];
    o->dim = n >= 7 && (v[6] == 1 || v[6] == 2) ? v[6] : -1;
    memset(&o->low, 0, sizeof o->low);
    if (n == 12 && v[9] >= 0 && v[9] <= 65535 && v[10] >= 0 && v[10] <= 65535 && v[11] >= 0 && v[11] <= 65535)
        o->low = (Lower){ 1, v[7], v[8], v[9], v[10], v[11] };
    if (dirty) *dirty = v[5] != 0;
    return 0;
}

static void light_file_write(const char *name, const Owner *o, int dirty, int publish) {
    char path[300], text[160], old[160];
    state_path(path, sizeof path, name);
    int l = snprintf(text, sizeof text, "%d %d %d %d %d %d %d", o->r, o->g, o->b, o->bright, o->drive, dirty ? 1 : 0, o->dim);
    if (o->low.valid)
        l += snprintf(text + l, sizeof text - l, " %d %d %d %d %d", o->low.colours, o->low.speed, o->low.r, o->low.g, o->low.b);
    snprintf(text + l, sizeof text - l, "\n");
    if (!read_first_line(path, old, sizeof old) && !strncmp(old, text, strlen(text) - 1) && strlen(old) == strlen(text) - 1) return;
    if (write_atomic(path, text, 0644, 1)) { say("can't save the owner's colour (%s): %s", name, strerror(errno)); return; }
    if (publish && o->valid && !g_dry) {
        char pub[300], t[80];
        snprintf(pub, sizeof pub, "%s/user_color", P.pub);
        snprintf(t, sizeof t, "%d %d %d %d\n", o->r, o->g, o->b, o->drive);
        write_atomic(pub, t, 0644, 0);
        chmod(P.pub, 0755);
    }
}

int saved_load(Owner *o, int *dirty) { return light_file_load("user_light", o, dirty); }
void saved_write(const Owner *o, int dirty) { light_file_write("user_light", o, dirty, 1); }

/* ---------- taking the lamp over and giving it back ---------- */
void snapshot_base(void) {
    if (g_dry) { base.valid = 0; return; }
    Owner o;
    int dirty = 0, have = !saved_load(&o, &dirty);
    LampStatus s;
    if (have && dirty) {
        base = o;
        if (!base.low.valid) lower_read(&base.low);     /* a copy without it: it was never ours */
        say("using the saved colour (rgb %d %d %d, level %d): the lamp may still show one of ours", o.r, o.g, o.b, o.bright);
    } else if (lamp_read(&s)) {
        owner_from(&s, &base);
        say("the owner's light read back: rgb %d %d %d, level %d, drive-mode colour %d", base.r, base.g, base.b, base.bright, base.drive);
        if (lower_read(&base.low))
            say("the owner's lower light: rgb %d %d %d, %s", base.low.r, base.low.g, base.low.b,
                base.low.colours == 2 ? "a colour of its own" : "one colour for both");
        saved_write(&base, 0);
        shows_owner(&base);
    } else if (have) {
        base = o;
        shows_owner(&base);
        say("no status reply from the lamp: using the saved colour (rgb %d %d %d, level %d)", o.r, o.g, o.b, o.bright);
    } else {
        base.valid = 0;
        say("couldn't read back the owner's colour (no reply): it won't be put back afterwards");
        return;
    }
    wheel_from_owner(base.r, base.g, base.b);
}

void take_over_lamp(int with_check) {
    forget_sent();
    check_at = with_check && !g_dry ? now_ms() + P.check_ms : -1;
    if (base.valid && !g_dry) saved_write(&base, 1);
    we_set_link = 0;
    link_sync();
}

/* The drive-mode colour (config 9) hides custom colours while on: off while Ambient+ drives the lamp, except in Pulse
   in the drive-mode colour, where the car picks the colour (on both lights) and only the brightness pulses. */
void link_sync(void) {
    if (pulse_drive_colour() && lower_is_ours()) lower_give_back(&base);
    if (g_dry || !C.override_drive_mode) return;
    int want = pulse_drive_colour() ? 2 : 1;
    int now = we_set_link ? (base.drive == 2 ? 1 : 2) : base.valid ? base.drive : 0;
    if (want == now) return;
    light_config(9, want, 1);
    we_set_link = !base.valid || base.drive != want;
    say(want == 2 ? "drive-mode colour on: the car picks Pulse's colour by drive mode"
                  : "drive-mode colour off while Ambient+ drives the lamp");
}

/* the order matters (seen on the car): the link off goes before the colour, on after it. -1: the lower light couldn't be told */
int apply_light(const Owner *o) {
    if (we_set_dim && o->dim > 0) light_config(8, o->dim, 1);
    we_set_dim = 0;
    music_dim_sent = -1;
    if (o->drive == 1) light_config(9, 1, 1);
    upper_rgb(o->r, o->g, o->b, 1);
    light_config(5, o->bright, 1);
    int r = lower_give_back(o);
    if (o->drive == 2) light_config(9, 2, 1);
    we_set_link = 0;
    return r | lower_done(o);       /* last: a slow answer holds up nothing else */
}

void restore_base(void) {
    check_cancel();
    wait_pending();
    if (!base.valid) return;
    int r = apply_light(&base);
    if (r) say("the lower light couldn't be told: it's put back the next time");
    if (!g_dry) { saved_write(&base, r != 0); change_save(); }
    say("the owner's light is back: rgb %d %d %d, level %d, drive-mode colour %d", base.r, base.g, base.b, base.bright, base.drive);
}

/* each music mode's own Dimmed in the dark switch (config 8) */
void music_dim(void) {
    int want = C.gauge_dim ? 2 : 1;
    if (want == music_dim_sent) return;
    if (want == base.dim && !we_set_dim) { music_dim_sent = want; return; }
    wait_pending();
    light_config(8, want, 1);
    music_dim_sent = want;
    if (want != base.dim) we_set_dim = 1;
}

/* the gauge modes' and effects' Dimmed in the dark */
void gauge_dim_apply(void) {
    wait_pending();
    int want = C.gauge_dim ? 2 : 1;
    if (want != base.dim || we_set_dim) { light_config(8, want, 1); we_set_dim = 1; }
}

/* ---------- the lamp check: commands get no reply, so 5 s after taking over (P.check_ms), read the lamp back ---------- */
void check_tick(void) {
    reap();
    if (check_at < 0 || now_ms() < check_at || g_dry || !base.valid || check_pid > 0) return;
    check_at = -1;
    pid_t p = fork();
    if (p == 0) {           /* its own process, so the capture never waits on the lamp */
        in_child = 1;
        LampStatus s;
        int r = 0;
        if (!lamp_read(&s)) r = 1;
        else {
            int lr = s.v[0] * 256 + s.v[1], lg = s.v[2] * 256 + s.v[3], lb = s.v[4] * 256 + s.v[5];
            int own = lr == base.r && lg == base.g && lb == base.b;
            if (sent_r >= 0 && (sent_r != base.r || sent_g != base.g || sent_b != base.b) && own) r |= 2;
            if (sent_raw >= 0 && sent_raw != base.bright && s.v[6] == base.bright) r |= 4;
        }
        _exit(r);
    }
    if (p > 0) check_pid = p;
}

static void check_result(int st) {
    if (!WIFEXITED(st) || WEXITSTATUS(st) > 7) return;
    int r = WEXITSTATUS(st);
    if (!r) { stats.chk[0]++; say("lamp check: the lamp shows what was sent"); return; }
    if (r & 1) { stats.chk[1]++; say("lamp check: the lamp didn't answer"); }
    if (r & 2) { stats.chk[2]++; say("lamp check: colours were sent, yet the lamp still reports the owner's colour"); }
    if (r & 4) { stats.chk[3]++; say("lamp check: brightness was sent, yet the lamp still reports the owner's level"); }
}

void check_cancel(void) {
    check_at = -1;
    if (check_pid > 0) { kill(check_pid, SIGKILL); waitpid(check_pid, NULL, 0); check_pid = 0; }
}

/* ---------- the settings from before Ambient+ was turned on ---------- */
static int original_exists(void) {
    char p[300];
    state_path(p, sizeof p, "original_light");
    return access(p, F_OK) == 0;
}

void original_record(void) {
    if (g_dry || original_exists()) return;
    Owner o;
    int dirty = 0;
    if (saved_load(&o, &dirty) || dirty) { snapshot_base(); base.valid = 0; }
    if (saved_load(&o, &dirty) || dirty) { say("couldn't read the light as it was before Ambient+, to keep it"); return; }
    light_file_write("original_light", &o, 0, 0);
    say("kept the light from before Ambient+: rgb %d %d %d, level %d, drive-mode colour %s, dimmed in the dark %s", o.r, o.g,
        o.b, o.bright, o.drive == 2 ? "on" : "off", o.dim == 2 ? "on" : o.dim == 1 ? "off" : "unknown");
}

void original_restore(void) {
    if (g_dry || !original_exists()) return;
    char p[300];
    state_path(p, sizeof p, "original_light");
    Owner o;
    if (light_file_load("original_light", &o, NULL)) { unlink(p); return; }
    wait_pending();
    base = o;
    we_set_dim = o.dim > 0;
    apply_light(&base);
    saved_write(&base, 0);
    base.valid = 0;
    unlink(p);
    say("the light from before Ambient+ is back: rgb %d %d %d, level %d, drive-mode colour %s", o.r, o.g, o.b, o.bright,
        o.drive == 2 ? "on" : "off");
}

/* a colour picked as the car's own: on both lights */
static void own_colour(Owner *o, int r, int g, int b) {
    o->r = r; o->g = g; o->b = b; o->drive = 1;
    if (o->low.valid) { o->low.r = r; o->low.g = g; o->low.b = b; }
}

static void original_set_colour(int r, int g, int b) {
    Owner o;
    if (g_dry || light_file_load("original_light", &o, NULL)) return;
    own_colour(&o, r, g, b);
    light_file_write("original_light", &o, 0, 0);
}

/* the owner's light when Ambient+ isn't driving: the clean saved copy, else read from the lamp */
static void base_when_idle(void) {
    Owner o;
    int dirty = 1;
    if (!saved_load(&o, &dirty) && !dirty) base = o;
    else snapshot_base();
}

/* Pulse can change the car's own settings, as its Settings page would (seen on the car, 2026-11-08) */
void pulse_car_apply(int active) {
    if (!C.enabled || mode_waits()) { pulse_applied = -1; return; }
    int pulse = !strcmp(C.mode, "pulse");
    if (pulse && C.pulse_color == -2 && !g_dry) {           /* the drive-mode colour: on now, and it stays on */
        if (pulse_applied == -2) return;
        if (active && base.valid) {
            light_config(9, 2, 1);      /* sent here: link_sync would compare with the owner's value just changed */
            base.drive = 2; we_set_link = 0;
            saved_write(&base, 1);
        } else if (!active) {
            light_config(9, 2, 1);
            base_when_idle();
            if (base.valid) { base.drive = 2; saved_write(&base, 0); }
            base.valid = 0;
        }
        pulse_applied = -2;
        say("Pulse: the drive-mode colour is now on in the car's settings");
        return;
    }
    if (pulse && C.pulse_color >= 0 && !C.pulse_set_car && !g_dry) {   /* a picked colour turns the link off for good */
        if (pulse_applied == -3) return;
        if (active && base.valid) {
            light_config(9, 1, 1);
            base.drive = 1; we_set_link = 0;
            saved_write(&base, 1);
        } else if (!active) {
            base_when_idle();
            light_config(9, 1, 1);
            if (base.valid) { light_own_colour(); base.drive = 1; saved_write(&base, 0); }   /* a colour must follow */
            base.valid = 0;
        }
        pulse_applied = -3;
        say("Pulse: a colour was picked, so the drive-mode colour is now off in the car's settings");
        return;
    }
    if (!pulse || !C.pulse_set_car || C.pulse_color < 0 || g_dry) { pulse_applied = -1; return; }
    int i = C.pulse_color;
    if (pulse_applied == i) return;
    int r = WR[i], g = WG[i], b = WB[i];
    if (active && base.valid) {
        light_config(9, 1, 1);
        own_colour(&base, r, g, b); we_set_link = 0;
        saved_write(&base, 1);
    } else if (!active) {
        Owner o;
        int dirty = 1, have = !saved_load(&o, &dirty) && !dirty;
        if (!have || o.drive != 1) light_config(9, 1, 1);
        upper_rgb(r, g, b, 1);
        if (have) base = o;
        else snapshot_base();
        if (base.valid) {
            if (base.drive == 2) say("Pulse: the drive-mode colour went off, as the car's settings do for a picked colour");
            own_colour(&base, r, g, b);
            lower_give_back(&base);
            saved_write(&base, 0);
        }
        base.valid = 0;
    }
    pulse_applied = i;
    original_set_colour(r, g, b);
    say("Pulse: colour #%d (%d %d %d) is now the car's own ambient colour", i, r, g, b);
}

/* ---------- another lighting mod on the same lamp ---------- */
static int lists_lamp_app(const char *mod_json) {
    FILE *f = fopen(mod_json, "r");
    if (!f) return 0;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, "\"" APP_ID "\"") != NULL;
}

int other_lamp_mod(void) {
    static long long last;
    static int was, checked;
    if (g_dry) return 0;
    long long t = P.clock ? P.clock() : now_ms();
    if (checked && t - last < 3000) return was;
    int first = !checked;
    checked = 1;
    last = t;
    char mods[200], found[256] = "";
    snprintf(mods, sizeof mods, "%s/mods", P.hmgapi);
    DIR *d = opendir(mods);
    if (d) {
        struct dirent *e;
        while (!found[0] && (e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            if (!P.nemesis && !strcmp(e->d_name, "ambient-plus")) continue;     /* this one; on NEMESIS it's another copy */
            char j[512];
            snprintf(j, sizeof j, "%s/%s/mod.json", mods, e->d_name);
            if (lists_lamp_app(j)) snprintf(found, sizeof found, "%s", e->d_name);
        }
        closedir(d);
    }
    char blocked[300];
    snprintf(blocked, sizeof blocked, "%s/blocked", P.pub);
    if (first && !found[0]) unlink(blocked);    /* left from before a restart, the other mod removed since */
    if (!!found[0] != was) {
        was = !!found[0];
        if (was) {
            say("another lighting mod is installed (%s): Ambient+ leaves the lamp to it until it's removed", found);
            char t2[300];
            snprintf(t2, sizeof t2, "%s\n", found);
            write_atomic(blocked, t2, 0644, 0);
        } else {
            say("the other lighting mod is gone: Ambient+ takes the lamp again");
            unlink(blocked);
        }
    }
    return was;
}

/* ---------- at boot: a run that didn't finish left one of our colours on the lamp ---------- */
void boot_restore(void) {
    Owner o;
    int dirty = 0;
    if (saved_load(&o, &dirty) || !dirty) { snapshot_base(); base.valid = 0; return; }
    base = o;
    int upper = 0, only_lower = 0;
    say("the last run didn't finish: putting the saved colour back (rgb %d %d %d, level %d)", o.r, o.g, o.b, o.bright);
    for (int i = 0; i < 20 && !stop_flag; i++) {
        for (int w = 0; i && w < P.boot_retry_ms && !stop_flag; w += 100) sleep_ms(100);
        if (stop_flag) break;
        we_set_dim = o.dim > 0;
        int told = !apply_light(&base);
        LampStatus s;
        Lower l;
        if (lamp_read(&s)) {
            int ok = base.drive == 2 ? s.v[8] == 2
                                     : s.v[0] * 256 + s.v[1] == base.r && s.v[2] * 256 + s.v[3] == base.g && s.v[4] * 256 + s.v[5] == base.b;
            upper |= ok;
            if (ok && base.low.valid) ok = told && lower_read(&l);      /* its service can be up later than the light's */
            if (ok) { saved_write(&base, 0); say("the saved colour is back on the lamp"); base.valid = 0; return; }
            if (upper && ++only_lower >= 5) break;
        }
    }
    if (upper && !stop_flag) {      /* only the lower light didn't answer: the car may not have it any more */
        base.low.valid = 0;
        saved_write(&base, 0);
        base.valid = 0;
        say("the saved colour is back on the lamp; the lower light didn't answer");
        return;
    }
    say("the lamp didn't confirm the saved colour: it's put back again next time Ambient+ lets go of the lamp");
    base.valid = 0;
}

/* ---------- the rate guard: at most max_changes_per_s commands in any second, as HMG-API's own guard allows ---------- */
#define RATE_RING 25
#define BEAT_RESERVE 2          /* of each second's commands, kept for beats */
static long long rate_ring[RATE_RING];
static int rate_pos;

int rate_ok(long long t, int beat) {
    int used = 0;
    for (int i = 0; i < RATE_RING; i++) if (rate_ring[i] && t - rate_ring[i] < 1000 && t >= rate_ring[i]) used++;
    int room = C.max_changes_per_s - (beat ? 0 : (C.max_changes_per_s > 4 ? BEAT_RESERVE : 0));
    return used < room && change_ok(!beat && paced());
}

void rate_note(long long t) { rate_ring[rate_pos] = t ? t : 1; rate_pos = (rate_pos + 1) % RATE_RING; }
void rate_reset(void) { memset(rate_ring, 0, sizeof rate_ring); rate_pos = 0; }

/* ---------- how many changes altogether ----------
   The car may save every change of its light to memory that wears out. So unless the owner has turned fast light changes
   on, no hour gets more than 120: there are 60 to hand, and one more comes each minute. With them on it's C.fast_rate a
   second, with two seconds' worth to hand. Every command counts, the lower light's and the car's own settings too. Giving
   the owner's light back is never held up; it only counts. */
#define CALM_ROOM 60
#define CALM_MS 60000
#define TAKE_ROOM 12            /* taking the lamp over and giving it back again */
#define TOLD_MS 3000            /* the app is told of a change that had to wait for this long */
static struct { double room; long long at; int known; } pace[2];        /* calm, fast */
static double short_of;         /* the room the last refused change needed */
static long long short_at;

static long long pace_clock(void) { return g_dry ? dry_t : now_ms(); }

double change_room(void) {
    int f = C.fast_changes;
    double full = f ? 2.0 * C.fast_rate : CALM_ROOM;
    long long now = pace_clock();
    if (!pace[f].known) { pace[f].known = 1; pace[f].room = full; }
    else if (now > pace[f].at) pace[f].room += (double)(now - pace[f].at) / (f ? 1000.0 / C.fast_rate : CALM_MS);
    pace[f].at = now;
    if (pace[f].room > full) pace[f].room = full;
    return pace[f].room;
}

static int room_for(double n) {
    if (change_room() >= n - 1e-6) return 1;
    short_of = n;
    short_at = pace_clock();
    return 0;
}

/* spare: this many must be left for something that matters more */
int change_ok(int spare) { return room_for(1 + spare); }
int take_ok(void) { return C.fast_changes || room_for(TAKE_ROOM); }

void change_note(void) {
    int f = C.fast_changes;
    stats.sent++;
    change_room();
    pace[f].room -= 1;
    if (pace[f].room < (f ? 0 : -CALM_ROOM)) pace[f].room = f ? 0 : -CALM_ROOM;
}

/* for the app: seconds until the change that is waiting can go out, 0 for none */
int change_wait(void) {
    if (C.fast_changes || !short_at || pace_clock() - short_at > TOLD_MS) return 0;
    double lack = short_of - change_room();
    return lack > 0 ? (int)ceil(lack * CALM_MS / 1000) : 0;
}

/* a restart of the head unit doesn't start the hour again. A clock that isn't set yet gives nothing; there is always room
   to take the lamp over once */
void change_load(void) {
    char path[300], line[60];
    int room;
    long long when;
    state_path(path, sizeof path, "changes");
    pace[0].room = CALM_ROOM;
    pace[0].at = now_ms();
    pace[0].known = 1;
    if (read_first_line(path, line, sizeof line) || sscanf(line, "%d %lld", &room, &when) != 2) return;
    double since = difftime(time(NULL), (time_t)when);
    double r = room + (since > 0 ? since * 1000 / CALM_MS : 0);
    pace[0].room = r < TAKE_ROOM ? TAKE_ROOM : r > CALM_ROOM ? CALM_ROOM : r;
}

void change_save(void) {
    char path[300], line[60];
    if (g_dry || in_child || C.fast_changes) return;
    state_path(path, sizeof path, "changes");
    snprintf(line, sizeof line, "%d %lld\n", (int)floor(change_room()), (long long)time(NULL));
    write_atomic(path, line, 0644, 0);
}
