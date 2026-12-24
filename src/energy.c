/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Power and efficiency from the car's EV service, the trip they're measured over, and the drive history the app's
 * gauge pages graph.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

#define ENERGY_TICK_MS 250
#define POWER_SPAN_MS 1000
#define TRIP_MIN_TENTHS 5
#define HIST_MAX_ROWS 28800     /* 8 hours, one row a second */
#define HIST_KEEP_ROWS 60       /* a drive shorter than a minute isn't kept */
#define HIST_FLUSH_BYTES 1200   /* about 30 rows */

int trip_scale = 185;   /* percent: the motors' energy leaves out the rest the battery supplies (one drive, 2026-11-07) */

/* getHEVStatus(flag): transaction 3. The reply's first word after the status is the value, ffffffff for none. */
int hev_get(int flag, int *v) {
    char f[12], out[512];
    snprintf(f, sizeof f, "%d", flag);
    char *argv[] = { P.service, "call", "com.hkmc.micom.hev", "3", "i32", f, NULL };
    run_output(argv, out, sizeof out);
    const char *p = strstr(out, "Parcel(00000000 ");
    if (!p) return 0;
    p += 16;
    char *e;
    unsigned long x = strtoul(p, &e, 16);
    if (e - p != 8 || x == 0xffffffffUL) return 0;
    *v = (int)(unsigned int)x;
    return 1;
}

/* ---------- power from the energy total: the change over about a second ---------- */
#define PW_N 32
static struct { long long t, wh; } pw[PW_N];
static int pw_n;

void power_reset(void) { pw_n = 0; }

int power_add(long long t, long long wh, double *kw) {
    if (pw_n && (wh < pw[pw_n - 1].wh - 1000 || t < pw[pw_n - 1].t)) pw_n = 0;
    if (pw_n == PW_N) { memmove(pw, pw + 1, (PW_N - 1) * sizeof pw[0]); pw_n--; }
    pw[pw_n].t = t; pw[pw_n].wh = wh; pw_n++;
    int k = -1;
    for (int i = pw_n - 2; i >= 0; i--) if (t - pw[i].t >= POWER_SPAN_MS) { k = i; break; }
    if (k < 0) return 0;
    double dt = (t - pw[k].t) / 1000.0, v = dt > 0 ? (wh - pw[k].wh) * 3.6 / dt : 0;
    if (dt <= 0 || v > 700 || v < -400) { pw[0] = pw[pw_n - 1]; pw_n = 1; return 0; }
    *kw = v;
    return 1;
}

/* regeneration counters only rise (a fall: they restarted); net counters rise driving and fall in regeneration */
long regen_step(long prev, long now) { long d = now >= prev ? now - prev : now; return d > 500 ? 0 : d; }
long net_step(long prev, long now) { long d = now - prev; return d > 500 || d < -500 ? 0 : d; }

/* ---------- the trip: this boot of the head unit, or since the car was last READY ---------- */
static pthread_mutex_t T_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    char boot[64];
    long odo, odo_start;        /* tenths of a km; -1 none */
    long motor, regen;          /* Wh this trip */
    double clim;
    int ready;                  /* 1 READY, 0 not, -1 unknown */
    int have_prev; long prev[4];
    int clim_w, m[4];
    long long last_full, last_change, last_save;
    double kw; long long kw_at;
    int new_trip;
} T = { .odo = -1, .odo_start = -1, .ready = -1 };

static void state_file(char *b, int len, const char *name) { snprintf(b, len, "%s/%s", P.state, name); }

void trip_save(void) {
    char path[300], text[200];
    state_file(path, sizeof path, "trip");
    snprintf(text, sizeof text, "%s %ld %ld %ld %.0f\n", T.boot, T.odo_start, T.motor, T.regen, T.clim);
    write_atomic(path, text, 0644, 1);
    T.last_save = now_ms();
}

void trip_load(void) {
    char line[200], path[300];
    memset(&T, 0, sizeof T);
    T.odo = T.odo_start = -1; T.ready = -1;
    if (read_first_line(P.boot_id, T.boot, sizeof T.boot) || !T.boot[0]) strcpy(T.boot, "?");
    for (char *c = T.boot; *c; c++) if (*c == ' ') *c = '_';
    state_file(path, sizeof path, "trip");
    if (read_first_line(path, line, sizeof line)) return;
    char boot[64];
    long odo, mot, gen;
    double clim;
    if (sscanf(line, "%63s %ld %ld %ld %lf", boot, &odo, &mot, &gen, &clim) == 5 && strcmp(T.boot, "?") && !strcmp(boot, T.boot)) {
        T.odo_start = odo; T.motor = mot; T.regen = gen; T.clim = clim;
        say("trip carries on (motor %ld Wh, regeneration %ld Wh)", mot, gen);
    }
}

static void publish_units(int u) {
    char p[300];
    snprintf(p, sizeof p, "%s/units", P.pub);
    write_atomic(p, u == 1 ? "km\n" : "mi\n", 0644, 0);
    chmod(P.pub, 0755);
}

static void energy_log(long long t) {
    char path[300], old[310], clock[16];
    if (!data_room) return;
    state_file(path, sizeof path, "energy.log");
    struct stat st;
    if (!stat(path, &st) && st.st_size > 1024 * 1024) { snprintf(old, sizeof old, "%s.1", path); rename(path, old); }
    FILE *f = fopen(path, "a");
    if (!f) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    strftime(clock, sizeof clock, "%H:%M:%S", &tm);
    fprintf(f, "%s t=%lld odo=%ld m1=%d m2=%d g1=%d g2=%d clim=%d | mot=%ld gen=%ld kw=%.1f\n", clock, t, T.odo, T.m[0], T.m[1],
            T.m[2], T.m[3], T.clim_w, T.motor, T.regen, T.kw_at && t - T.kw_at < 2000 ? T.kw : 0.0);
    fclose(f);
}

/* one sample (4 a second); a full one (once a second) also reads READY, the odometer, the climate and the units */
void energy_sample(int full) {
    long long t = now_ms();
    int m[4];
    int ok = hev_get(71, &m[0]) && hev_get(72, &m[1]) && hev_get(89, &m[2]) && hev_get(90, &m[3]);
    int r = -1, o = -1, c = -1, u = -1;
    int have_r = full && hev_get(44, &r) && (r == 0 || r == 1);
    int have_o = full && hev_get(31, &o);
    int have_c = full && hev_get(66, &c) && c >= 0 && c <= 20000;
    int have_u = full && hev_get(12, &u) && (u == 1 || u == 2);
    pthread_mutex_lock(&T_lock);
    int changed = 0;
    if (have_r) {
        if (r == 1 && T.ready == 0) {   /* READY again: the cluster's Current Drive restarts, and so does the trip */
            T.motor = T.regen = 0; T.clim = 0; T.odo_start = -1; T.new_trip = 1;
            say("the car is READY again: a new trip");
        }
        T.ready = r;
    }
    if (have_o) {
        if (T.odo_start < 0 || o < T.odo_start) T.odo_start = o;
        if (o != T.odo) changed = 1;
        T.odo = o;
    }
    if (full) {
        if (have_c) { if (T.last_full) T.clim += c * (double)(t - T.last_full) / 3600000.0; T.clim_w = c; }
        T.last_full = t;
    }
    if (have_u && u != car_unit) { car_unit = u; publish_units(u); }
    if (ok) {
        if (T.have_prev) {
            long d[4] = { net_step(T.prev[0], m[0]), net_step(T.prev[1], m[1]), regen_step(T.prev[2], m[2]), regen_step(T.prev[3], m[3]) };
            T.motor += d[0] + d[1];
            T.regen += d[2] + d[3];
            if (d[0] || d[1] || d[2] || d[3]) changed = 1;
        }
        for (int i = 0; i < 4; i++) { T.prev[i] = m[i]; T.m[i] = m[i]; }
        T.have_prev = 1;
        double kw;
        if (power_add(t, T.motor, &kw)) { T.kw = kw; T.kw_at = t; }
    }
    if (changed) T.last_change = t;
    if (full && ok && T.last_change && t - T.last_change <= 10000) energy_log(t);
    if (T.new_trip || t - T.last_save >= 30000 || (changed && t - T.last_save >= 5000)) { T.new_trip = 0; trip_save(); }
    pthread_mutex_unlock(&T_lock);
}

int read_power(double *kw) {
    pthread_mutex_lock(&T_lock);
    int ok = T.kw_at && now_ms() - T.kw_at <= 5000;
    if (ok) *kw = T.kw;
    pthread_mutex_unlock(&T_lock);
    return ok;
}

int trip_eff(double *v, int km) {
    pthread_mutex_lock(&T_lock);
    long tenths = T.odo - T.odo_start;
    double kwh = (T.motor * trip_scale / 100.0 + T.clim) / 1000;
    int have = T.odo >= 0 && T.odo_start >= 0;
    pthread_mutex_unlock(&T_lock);
    if (!have) return 0;
    if (tenths < TRIP_MIN_TENTHS || kwh <= 0.05) return -1;
    double mi = (tenths / 10.0 / KMH_PER_MPH) / kwh, x = km ? mi * KMH_PER_MPH : mi;
    if (!(x > 0 && x < 30)) return 0;
    *v = x;
    return 1;
}

/* the cluster's average: unit 2 mi/kWh, 1 kWh/100 km (seen with the car set to km), 3 km/kWh (a guess) */
double avg_eff_of(int unit, int tenths, int km) {
    double v = tenths / 10.0, mi;
    if (unit == 1) mi = v > 0 ? 100 / (v * KMH_PER_MPH) : 0;
    else if (unit == 3) mi = v / KMH_PER_MPH;
    else mi = v;
    return km ? mi * KMH_PER_MPH : mi;
}

int avg_eff(double *v, int km) {
    int u, t;
    if (!hev_get(1, &u) || !hev_get(2, &t) || t <= 0 || t >= 1000) return 0;
    *v = avg_eff_of(u, t, km);
    return 1;
}

/* ---------- the drive history: drive_0.csv (this or the last drive) and drive_1.csv (the one before) ---------- */
static pthread_mutex_t H_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    int open; char key[100]; long long start; int rows;
    char buf[2048]; int len;
    long long avg_at; double avg; int avg_ok;
} H;

static void hist_path(char *b, int len, int n) { snprintf(b, len, "%s/drive_%d.csv", P.pub, n); }

static void hist_flush_locked(void) {
    if (!H.len) return;
    if (!data_room) { H.len = 0; return; }
    char p[300];
    hist_path(p, sizeof p, 0);
    int fd = open(p, O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd >= 0) {
        if (write(fd, H.buf, H.len) != H.len) say("drive history: can't write: %s", strerror(errno));
        fchmod(fd, 0644);
        close(fd);
    }
    H.len = 0;
}

void history_flush(void) { pthread_mutex_lock(&H_lock); hist_flush_locked(); pthread_mutex_unlock(&H_lock); }

void history_reset(void) { pthread_mutex_lock(&H_lock); memset(&H, 0, sizeof H); pthread_mutex_unlock(&H_lock); }

static void hist_open(const char *key) {
    char p0[300], p1[300], line[200];
    hist_path(p0, sizeof p0, 0);
    hist_path(p1, sizeof p1, 1);
    snprintf(H.key, sizeof H.key, "%s", key);
    H.open = 1; H.rows = 0; H.len = 0; H.start = (long long)time(NULL);
    FILE *f = fopen(p0, "r");
    int header = 0, rows = 0, same = 0;
    if (f) {
        if (fgets(line, sizeof line, f) && !strncmp(line, "# drive ", 8)) {
            header = 1;
            char b[64];
            long odo;
            long long st = 0;
            int n = sscanf(line + 8, "%63s %ld %lld", b, &odo, &st);
            char k[100];
            snprintf(k, sizeof k, "%s %ld", b, odo);
            if (n >= 2 && !strcmp(k, key)) { same = 1; if (n == 3) H.start = st; }
        }
        while (fgets(line, sizeof line, f)) if (line[0] != '#') rows++;
        fclose(f);
    }
    if (same) { H.rows = rows; return; }
    mkdir_for(p0);
    chmod(P.pub, 0755);
    if (header && rows >= HIST_KEEP_ROWS) rename(p0, p1);
    int fd = open(p0, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd >= 0) {
        char h[160];
        int n = snprintf(h, sizeof h, "# drive %s %lld\n", key, H.start);
        if (write(fd, h, n) != n) say("drive history: can't write: %s", strerror(errno));
        fchmod(fd, 0644);
        close(fd);
    }
    say("drive history: a new drive");
}

static void fmt_val(char *b, int len, int ok, const char *fmt, double v) { if (ok) snprintf(b, len, fmt, v); else snprintf(b, len, "-"); }

/* once a second: speed, power and both efficiencies, so the app can show what the light did, or would do */
void history_tick(void) {
    pthread_mutex_lock(&T_lock);
    int skip = T.ready == 0 || T.odo < 0 || T.odo_start < 0;
    char key[100];
    snprintf(key, sizeof key, "%s %ld", T.boot, T.odo_start);
    pthread_mutex_unlock(&T_lock);
    if (skip) return;
    double sp = 0, kw = 0, tr = 0;
    int sp_ok = !g_dry && read_speed(&sp), kw_ok = read_power(&kw), tr_ok = trip_eff(&tr, 0) == 1;
    long long now = now_ms();
    pthread_mutex_lock(&H_lock);
    if (!H.avg_at || now - H.avg_at >= 10000) { H.avg_ok = avg_eff(&H.avg, 0); H.avg_at = now; }
    int fresh = 0;
    if (!H.open || strcmp(key, H.key)) { hist_flush_locked(); hist_open(key); fresh = 1; }
    char a[16], b[16], c[16], d[16], row[120];
    fmt_val(a, sizeof a, sp_ok, "%.1f", sp);
    fmt_val(b, sizeof b, kw_ok, "%.1f", kw);
    fmt_val(c, sizeof c, tr_ok, "%.2f", tr);
    fmt_val(d, sizeof d, H.avg_ok, "%.2f", H.avg);
    snprintf(row, sizeof row, "%lld %s %s %s %s\n", (long long)time(NULL), a, b, c, d);
    if (H.rows < HIST_MAX_ROWS) {
        int rl = (int)strlen(row);
        if (H.len + rl >= (int)sizeof H.buf) hist_flush_locked();
        memcpy(H.buf + H.len, row, rl);
        H.len += rl;
        H.rows++;
        if (H.len > HIST_FLUSH_BYTES) hist_flush_locked();
    }
    long long start = H.start;
    pthread_mutex_unlock(&H_lock);
    char m[160];
    if (fresh) { int n = snprintf(m, sizeof m, "histdrive %lld\n", start); meter_broadcast(m, n); }
    int n = snprintf(m, sizeof m, "hist %s", row);
    meter_broadcast(m, n);
}

/* a new meter client: the drive so far that isn't on disk yet, in one send */
void history_hello(int fd) {
    pthread_mutex_lock(&H_lock);
    if (H.open) {
        static char out[sizeof H.buf * 2 + 64];
        int n = snprintf(out, sizeof out, "histdrive %lld\n", H.start);
        for (char *p = H.buf, *end = H.buf + H.len; p < end;) {
            char *nl = memchr(p, '\n', end - p);
            if (!nl) break;
            n += snprintf(out + n, sizeof out - n, "hist %.*s\n", (int)(nl - p), p);
            p = nl + 1;
        }
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#endif
        (void)!send(fd, out, n, flags | MSG_DONTWAIT);
    }
    pthread_mutex_unlock(&H_lock);
}

/* ---------- the sampler: its own thread, from the car's start to its stop, whatever the mode ---------- */
static void *energy_thread(void *arg) {
    (void)arg;
    long long last_hist = 0;
    for (int k = 0; !stop_flag; k++) {
        long long t0 = now_ms();
        energy_sample(k % 4 == 0);
        if (now_ms() - last_hist >= 1000) { history_tick(); last_hist = now_ms(); }
        long long left = ENERGY_TICK_MS - (now_ms() - t0);
        if (left > 0) sleep_ms((int)left);
    }
    return NULL;
}

void energy_start(void) {
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, energy_thread, NULL)) say("the energy sampler didn't start: Power and the trip average won't work");
    pthread_attr_destroy(&at);
}
