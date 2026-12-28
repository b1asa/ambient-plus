/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Power and efficiency from the car's EV service, the trip they're measured over, and the drive history the app's
 * gauge pages graph.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

#define ENERGY_TICK_MS 250
#define POWER_TICK_MS 100
#define TRIP_MIN_TENTHS 5
#define HIST_MAX_ROWS 28800     /* 8 hours, one row a second */
#define HIST_KEEP_ROWS 60       /* a drive shorter than a minute isn't kept */
#define HIST_FLUSH_BYTES 1200   /* about 30 rows */

int trip_scale = 185;   /* percent: the motors' energy leaves out the rest the battery supplies (one drive, 2026-11-07) */

/* The lamp's helper asks the car itself, in well under 1 ms: 1 a value, 0 the car has none, -1 not answered here */
static volatile int hev_helped;     /* the last value came that way */

static int hev_ask(int flag, int *v) {
    char q[16], a[64], w[24], *e;
    int f;
    snprintf(q, sizeof q, "hev.%d", flag);
    if (!car_link_ask(q, a, sizeof a) || sscanf(a, "hev.%d %23s", &f, w) != 2 || f != flag) return -1;
    if (!strcmp(w, "-")) return 0;
    long x = strtol(w, &e, 10);
    if (*e) return -1;
    *v = (int)x;
    return 1;
}

/* getHEVStatus(flag): transaction 3. Without the helper through `service call`, which starts a program each time: the
   reply's first word after the status is the value, ffffffff for none. */
int hev_get(int flag, int *v) {
    int r = hev_ask(flag, v);
    hev_helped = r >= 0;
    if (r >= 0) return r;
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

/* ---------- power from the motors' energy totals ----------
   The totals count whole Wh, so power is how fast they change, timed from one change to another: a calm value over at
   least 0.6 s, and a quick, rougher one over at least 0.3 s (three readings, where those come slower). The calm one counts
   until the two clearly differ: then the car's power has just changed, and the quick one leads. */
#define POWER_CALM_MS 600
#define POWER_QUICK_MS 300
#define POWER_REST_MS 1000          /* a total that stood still this long: no power */
#define PW_N 32
typedef struct { int n; struct { long long t, before; long wh; } at[PW_N]; } Changes;   /* before: last seen without it */
static Changes pw[2];               /* each motor's, the oldest first */
static long long pw_first, pw_seen[2], pw_gap;

void power_reset(void) { pw[0].n = pw[1].n = 0; pw_first = 0; }

void power_add(int motor, long long t, long wh) {
    Changes *c = &pw[motor];
    if (c->n && (labs(wh - c->at[c->n - 1].wh) > 500 || t < pw_seen[motor])) power_reset();    /* the total restarted */
    if (!pw_first) pw_first = t;
    if (c->n) pw_gap = t - pw_seen[motor];
    if (!c->n || wh != c->at[c->n - 1].wh) {
        if (c->n == PW_N) memmove(c->at, c->at + 1, --c->n * sizeof c->at[0]);
        c->at[c->n].before = c->n ? pw_seen[motor] : t;
        c->at[c->n].t = t;
        c->at[c->n++].wh = wh;
    }
    pw_seen[motor] = t;
}

/* one motor's kW, over at least that long */
static double motor_kw(const Changes *c, long long t, int over) {
    int last = c->n - 1, i = last;
    if (last < 1) return 0;
    do i--; while (i > 0 && c->at[last].t - c->at[i].t < over);
    double ms = c->at[last].t - c->at[i].t, still = c->at[i + 1].before - c->at[i].t - POWER_REST_MS;
    if (still > 0) ms -= still;     /* it was standing: what came next gathered in a second at most */
    if (ms < 1) return 0;
    double kw = (c->at[last].wh - c->at[i].wh) * 3600.0 / ms, usual = ms / (last - i), quiet = t - c->at[last].t;
    if (usual > POWER_REST_MS) usual = POWER_REST_MS;
    if (quiet > usual + POWER_REST_MS) return 0;
    if (quiet > usual) {            /* the next change is late: less power by now, at most a Wh in the time since */
        double most = 3600 / (quiet - usual);
        kw *= usual / quiet;
        kw = kw > most ? most : kw < -most ? -most : kw;
    }
    return kw;
}

/* 0: not a second of samples yet, or more than any car does */
int power_now(long long t, double *kw) {
    if (!pw_first || t - pw_first < POWER_REST_MS) return 0;
    int three = (int)(3 * pw_gap) - 20, q = three > POWER_QUICK_MS ? three : POWER_QUICK_MS, c = three > POWER_CALM_MS ? three : POWER_CALM_MS;
    double calm = motor_kw(&pw[0], t, c) + motor_kw(&pw[1], t, c);
    double more = motor_kw(&pw[0], t, q) + motor_kw(&pw[1], t, q) - calm;
    double rough = 8 + fabs(calm) / 10;     /* what whole Wh and uneven answers alone can make them differ */
    if (fabs(more) > rough) calm += more > 0 ? more - rough : more + rough;
    if (calm > 700 || calm < -400) { power_reset(); return 0; }
    *kw = calm;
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
    int have_net, have_gen; long prev[4];
    int clim_w, m[4];
    long long last_full, last_change, last_save;
    double kw; long long kw_at;
    int asked, moved;           /* samples since the last full one, and those in which a motor's total had changed */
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

/* the second in which the motors' totals changed most often, and how often they were read then: how fast the car is */
static int pace[2];
void power_pace(int *changes, int *reads) { *changes = pace[0]; *reads = pace[1]; }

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
    fprintf(f, "%s t=%lld odo=%ld m1=%d m2=%d g1=%d g2=%d clim=%d | mot=%ld gen=%ld kw=%.1f new=%d/%d\n", clock, t, T.odo, T.m[0], T.m[1],
            T.m[2], T.m[3], T.clim_w, T.motor, T.regen, T.kw_at && t - T.kw_at < 2000 ? T.kw : 0.0, T.moved, T.asked);
    fclose(f);
}

/* one sample, of the motors' totals; a full one (once a second) also reads what they regenerated, READY, the odometer,
   the climate and the units */
void energy_sample(int full) {
    int m[4];
    long long at[2];
    int net = hev_get(71, &m[0]);
    at[0] = now_ms();
    net = net && hev_get(72, &m[1]);
    at[1] = now_ms();
    int gen = full && net && hev_get(89, &m[2]) && hev_get(90, &m[3]);
    int r = -1, o = -1, c = -1, u = -1;
    int have_r = full && hev_get(44, &r) && (r == 0 || r == 1);
    int have_o = full && hev_get(31, &o);
    int have_c = full && hev_get(66, &c) && c >= 0 && c <= 20000;
    int have_u = full && hev_get(12, &u) && (u == 1 || u == 2);
    long long t = now_ms();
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
    if (net) {
        T.asked++;
        if (T.have_net) {
            long a = net_step(T.prev[0], m[0]), b = net_step(T.prev[1], m[1]);
            T.motor += a + b;
            if (a || b) { changed = 1; T.moved++; }
        }
        for (int i = 0; i < 2; i++) { T.prev[i] = T.m[i] = m[i]; power_add(i, at[i], m[i]); }
        T.have_net = 1;
        double kw;
        if (power_now(at[1], &kw)) { T.kw = kw; T.kw_at = at[1]; }
    }
    if (gen) {
        if (T.have_gen) {
            long g = regen_step(T.prev[2], m[2]) + regen_step(T.prev[3], m[3]);
            T.regen += g;
            if (g) changed = 1;
        }
        for (int i = 2; i < 4; i++) T.prev[i] = T.m[i] = m[i];
        T.have_gen = 1;
    }
    if (changed) T.last_change = t;
    if (full && net && T.last_change && t - T.last_change <= 10000) energy_log(t);
    if (full) {
        if (T.moved > pace[0]) { pace[0] = T.moved; pace[1] = T.asked; }
        T.asked = T.moved = 0;
    }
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

/* once a second: speed, power, both efficiencies, the pedal and the speed limit (km/h) if the light follows it, so the app
   can show what the light did, or would do */
void history_tick(void) {
    pthread_mutex_lock(&T_lock);
    int skip = T.ready == 0 || T.odo < 0 || T.odo_start < 0;
    char key[100];
    snprintf(key, sizeof key, "%s %ld", T.boot, T.odo_start);
    pthread_mutex_unlock(&T_lock);
    if (skip) return;
    double sp = 0, kw = 0, tr = 0, ft = 0;
    int sp_ok = !g_dry && read_speed(&sp), kw_ok = read_power(&kw), tr_ok = trip_eff(&tr, 0) == 1, ft_ok = !g_dry && read_pedal(&ft);
    long long now = now_ms();
    pthread_mutex_lock(&H_lock);
    if (!H.avg_at || now - H.avg_at >= 10000) { H.avg_ok = avg_eff(&H.avg, 0); H.avg_at = now; }
    int fresh = 0;
    if (!H.open || strcmp(key, H.key)) { hist_flush_locked(); hist_open(key); fresh = 1; }
    int sign = night_drive() || !strcmp(C.mode, "speed") ? limit_shown() : 0;
    char a[16], b[16], c[16], d[16], e[16], l[16], row[140];
    fmt_val(a, sizeof a, sp_ok, "%.1f", sp);
    fmt_val(b, sizeof b, kw_ok, "%.1f", kw);
    fmt_val(c, sizeof c, tr_ok, "%.2f", tr);
    fmt_val(d, sizeof d, H.avg_ok, "%.2f", H.avg);
    fmt_val(e, sizeof e, ft_ok, "%.0f", ft);
    fmt_val(l, sizeof l, sign > 0, "%.1f", speed_in_kmh() ? sign : sign * KMH_PER_MPH);
    snprintf(row, sizeof row, "%lld %s %s %s %s %s %s\n", (long long)time(NULL), a, b, c, d, e, l);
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

/* ---------- the sampler: its own thread, from the car's start to its stop, whatever the mode ----------
   While Power has the light it reads 10 times a second, if the helper answers, which starts no programs. */
int energy_tick(void) { return hev_helped && !strcmp(C.mode, "power") ? POWER_TICK_MS : ENERGY_TICK_MS; }

static void *energy_thread(void *arg) {
    (void)arg;
    long long last_full = 0;
    while (!stop_flag) {
        long long t0 = now_ms();
        int full = t0 - last_full >= 1000 - POWER_TICK_MS / 2;
        energy_sample(full);
        if (full) { history_tick(); last_full = t0; }
        long long left = energy_tick() - (now_ms() - t0);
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
