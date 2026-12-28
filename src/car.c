/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The car's speed and Park, through HMG-API's vehicle socket (on NEMESIS through the lamp helper, nemesis.c), and how a
   reading becomes a wheel colour. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include "ambientd.h"

#define SPEED_POLL_MS 500
#define SPEED_LOST_MS 15000
#define GAUGE_HOLD 0.8          /* of the way to the next colour; over 0.5, under 1, so that the ends are always reached */

volatile int car_unit;

/* one question, one answer per connection: "read <name>\n" */
int vehicle_read(const char *name, char *buf, int len) {
    buf[0] = 0;
    if (P.nemesis) return car_link_ask(name, buf, len);
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    struct timeval tv = { 1, 0 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    static const char sock[] = "hmgapi-vehicle";       /* abstract: the name starts with a NUL */
    memcpy(a.sun_path + 1, sock, sizeof sock - 1);
    socklen_t al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + sizeof sock - 1);
    int n = 0;
    if (!connect(fd, (struct sockaddr *)&a, al)) {
        char q[96];
        int ql = snprintf(q, sizeof q, "read %s\n", name);
        if (send(fd, q, ql, 0) == ql) {
            while (n < len - 1) {
                ssize_t r = recv(fd, buf + n, len - 1 - n, 0);
                if (r <= 0) break;
                n += (int)r;
                buf[n] = 0;
                if (strchr(buf, '\n')) break;
            }
        }
    }
    close(fd);
    buf[n] = 0;
    char *nl = strchr(buf, '\n');
    if (nl) nl[1] = 0;
    return n > 0;
}

int parse_speed_reply(const char *b, double *kmh) {
    const char *p = strstr(b, "speed ");
    if (!p) return 0;
    p += 6;
    char *e;
    double v = strtod(p, &e);
    if (e == p || v < 0 || v > 400) return 0;
    *kmh = v;
    return 1;
}

/* "gear.park 1" in Park, "gear.park 0" not; "-" (no value) or anything else unknown (-1) */
int parse_park_reply(const char *b) {
    const char *p = strstr(b, "gear.park ");
    if (!p) return -1;
    p += 10;
    return (*p == '1' || *p == '0') && (p[1] == 0 || p[1] == '\n' || p[1] == '\r') ? *p - '0' : -1;
}

int read_speed(double *kmh) {
    char b[128];
    return vehicle_read("speed", b, sizeof b) && parse_speed_reply(b, kmh);
}

/* Park, for calmer while driving: a thread asks once a second, so the music never waits on the socket. -1 until known
   or when the car doesn't say: treated as driving. --analyze: AP_PARK (1 by default: the full show). */
static volatile int park_now = -1;

static void *park_thread(void *arg) {
    (void)arg;
    int last = -2;
    while (!stop_flag) {
        char b[128];
        int v = vehicle_read("gear.park", b, sizeof b) ? parse_park_reply(b) : -1;
        park_now = v;
        if (v != last) {
            say("car: %s", v == 1 ? "in Park" : v == 0 ? "out of Park" : "Park unknown (calmer while driving counts it as driving)");
            last = v;
        }
        sleep_ms(1000);
    }
    return NULL;
}

static void start_thread(void *(*fn)(void *), const char *fail) {
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, fn, NULL)) say("%s", fail);
    pthread_attr_destroy(&at);
}

int park_state(void) {
    if (g_dry) { const char *e = getenv("AP_PARK"); return e ? atoi(e) : 1; }
    static int started;
    if (!started) { started = 1; start_thread(park_thread, "car: the Park reader can't start: calmer while driving stays on"); }
    return park_now;
}

/* Night Drive's speed: a thread asks every SPEED_POLL_MS while Night Drive is on. --analyze: AP_SPEED (km/h, 0). */
static volatile double speed_now = -1;

static void *speed_thread(void *arg) {
    (void)arg;
    long long last_ok = 0;
    int was = -1;
    while (!stop_flag) {
        if (night_drive()) {
            double v;
            long long t = now_ms();
            if (read_speed(&v)) { speed_now = v; last_ok = t; }
            else if (t - last_ok > SPEED_LOST_MS) speed_now = -1;
            limit_tick(t);
            int known = speed_now >= 0;
            if (known != was) { say("Night Drive: %s", known ? "speed readings coming in" : "no speed reading: the low-speed colour"); was = known; }
            if (known) {
                char b[64];
                double s = speed_now;
                static int shown = -1;
                int n = speed_line(b, sizeof b, s, shown = speed_light_index(s, shown));
                meter_broadcast(b, n);
            }
        } else was = -1;
        sleep_ms(SPEED_POLL_MS);
    }
    return NULL;
}

double night_speed(void) {
    if (g_dry) { const char *e = getenv("AP_SPEED"); return e ? atof(e) : 0; }
    static int started;
    if (!started) { started = 1; start_thread(speed_thread, "Night Drive: the speed reader can't start: the low-speed colour"); }
    return speed_now;
}

/* The lamp only takes wheel colours, so a gauge walks the short way round the wheel from colour a (at lo) to colour b
   (at hi), leaving out pale colours the owner didn't pick as an end; the readings are shared evenly over the rest. */
int gauge_walk_held(double v, double lo, double hi, int a, int b, int held) {
    int d = ((b - a) % 64 + 64) % 64;
    if (d > 32) d -= 64;
    int path[65], n = 0, dir = d > 0 ? 1 : -1;
    path[n++] = a;
    for (int k = 1; k <= abs(d); k++) {
        int i = ((a + dir * k) % 64 + 64) % 64;
        if (i == b || !pale_tab[i]) path[n++] = i;
    }
    double x = hi > lo ? (v - lo) / (hi - lo) : (v >= lo ? 1 : 0);
    if (x < 0) x = 0;
    if (x > 1) x = 1;
    double at = x * (n - 1);
    int k = (int)lround(at);
    /* a reading on the edge between two colours would flicker: the one shown stays until the reading is well past it */
    for (int i = k > 0 ? k - 1 : 0; i <= k + 1 && i < n; i++) if (path[i] == held && fabs(at - i) < GAUGE_HOLD) return held;
    return path[k];
}

int gauge_walk(double v, double lo, double hi, int a, int b) { return gauge_walk_held(v, lo, hi, a, b, -1); }

int speed_in_kmh(void) { return !strcmp(C.speed_unit, "kmh") || (!strcmp(C.speed_unit, "auto") && car_unit == 1); }
int eff_in_km(void) { return !strcmp(C.eff_unit, "km") || (!strcmp(C.eff_unit, "auto") && car_unit == 1); }

/* ---------- the speed limit the car shows ----------
   With the setting speed_limit (0, 5 or 10; -1 is off) the high colour comes that far over the number on the car's own
   speed-limit sign: 5 or 10 mph, or 10 or 20 km/h. The lamp's helper reads the sign (SpeedSign), on HMG-API too. While the
   car shows none, the owner's range counts, so the light always has one. */
#define LIMIT_ASK_MS 1000
#define LIMIT_HOLD_MS 20000     /* a sign that goes out, at a junction or on a ramp, counts this much longer */
#define LIMIT_GAP_MS 5000       /* not looked at for this long: another mode had the light */
#define LIMIT_EASE_MPH 15       /* a second: a new limit moves the colour over a second or two, not at once */
#define LIMIT_EASE_KMH 25
#define LIMIT_MOST_MPH 90       /* no sign in mph says more: then it isn't in mph, or isn't a sign */
static volatile int limit_sign, limit_end = -1;     /* the sign, 0 none; the range's high end now, in tenths, -1 not known */
static long long limit_asked, limit_seen, limit_was;

/* "speed.limit 45"; "-" and anything else: 0 */
int parse_limit_reply(const char *b) {
    const char *p = strstr(b, "speed.limit ");
    if (!p) return 0;
    p += 12;
    char *e;
    long v = strtol(p, &e, 10);
    return e != p && (*e == 0 || *e == '\n' || *e == '\r') && v >= 5 && v <= (speed_in_kmh() ? 160 : LIMIT_MOST_MPH) ? (int)v : 0;
}

int speed_over(void) { return C.speed_limit * (speed_in_kmh() ? 2 : 1); }
int limit_shown(void) { return C.speed_limit >= 0 ? limit_sign : 0; }
void limit_forget(void) { limit_sign = 0; limit_end = -1; limit_asked = limit_seen = limit_was = 0; }

void limit_tick(long long now) {
    if (C.speed_limit < 0) { if (limit_was) limit_forget(); return; }
    long long gap = now - limit_was;
    if (!limit_was || gap > LIMIT_GAP_MS || gap < 0) limit_forget();
    if (!limit_asked || now - limit_asked >= LIMIT_ASK_MS) {
        char b[64];
        int v = car_link_ask("speed.limit", b, sizeof b) ? parse_limit_reply(b) : 0;
        limit_asked = now;
        if (v) limit_seen = now;
        if (v || now - limit_seen >= LIMIT_HOLD_MS) {
            if (!v != !limit_sign) say(v ? "the car shows a speed limit (%d): the colours follow it" : "the car shows no speed limit: the colours' own range", v);
            limit_sign = v;
        }
    }
    int to = 10 * (limit_sign ? limit_sign + speed_over() : C.speed_high), end = limit_end;
    if (end < 0) end = to;
    else {
        int step = (int)((speed_in_kmh() ? LIMIT_EASE_KMH : LIMIT_EASE_MPH) * gap / 100);
        end = abs(to - end) <= step ? to : to > end ? end + step : end - step;
    }
    limit_end = end;
    limit_was = now;
}

/* the owner's range, stretched to end where the limit says */
void speed_range(double *lo, double *hi) {
    int end = limit_end;
    *lo = C.speed_low;
    *hi = C.speed_high;
    if (C.speed_limit < 0 || end < 0) return;
    *hi = end / 10.0;
    if (C.speed_high > 0) *lo *= *hi / C.speed_high;
}

int speed_wheel_index(double kmh) {
    double f = speed_in_kmh() ? 1 : KMH_PER_MPH, lo, hi;
    speed_range(&lo, &hi);
    return gauge_walk(kmh, lo * f, hi * f, C.speed_color_low, C.speed_color_high);
}

/* Without fast light changes the light takes the colours in SPEED_STEPS steps, each for its share of the range. The one
   shown stays until the speed is well past its edge, so driving along one doesn't go back and forth. */
#define SPEED_STEPS 4
#define STEP_HOLD 0.15          /* of a step */
int speed_light_index(double kmh, int held) {
    if (C.fast_changes) return speed_wheel_index(kmh);
    double f = speed_in_kmh() ? 1 : KMH_PER_MPH, lo, hi;
    speed_range(&lo, &hi);
    lo *= f; hi *= f;
    double at = hi > lo ? (kmh - lo) / (hi - lo) * SPEED_STEPS : kmh >= lo ? SPEED_STEPS : 0;
    int k = at < 0 ? 0 : at >= SPEED_STEPS ? SPEED_STEPS - 1 : (int)at;
    for (int i = k > 0 ? k - 1 : 0; i <= k + 1 && i < SPEED_STEPS; i++) {
        int c = gauge_walk(i, 0, SPEED_STEPS - 1, C.speed_color_low, C.speed_color_high);
        if (c == held && at > i - STEP_HOLD && at < i + 1 + STEP_HOLD) return held;
    }
    return gauge_walk(k, 0, SPEED_STEPS - 1, C.speed_color_low, C.speed_color_high);
}

/* "speed 42.00 30": the speed in the car's unit and the colour; with the limit in use a third, the sign, or 0 for none */
int speed_line(char *b, int len, double kmh, int idx) {
    int n = snprintf(b, len, "speed %.2f %d", speed_in_kmh() ? kmh : kmh / KMH_PER_MPH, idx);
    if (C.speed_limit >= 0) n += snprintf(b + n, len - n, " %d", limit_shown());
    return n + snprintf(b + n, len - n, "\n");
}

/* regeneration (below 0 kW) gets its own stretch of colours */
int power_wheel_index(double kw, int held) {
    double zero = 0 < C.power_low ? C.power_low : 0 > C.power_high ? C.power_high : 0;
    if (kw <= zero) return gauge_walk_held(kw, C.power_low, zero, C.power_color_low, C.power_color_zero, held);
    return gauge_walk_held(kw, zero, C.power_high, C.power_color_zero, C.power_color_high, held);
}

int pedal_wheel_index(double pct, int held) {
    return gauge_walk_held(pct, C.pedal_low, C.pedal_high, C.pedal_color_low, C.pedal_color_high, held);
}

/* ---------- the accelerator pedal ----------
   The car's framework gives a number and doesn't say of what: percent, or the car's own 0 to 255. Its steps tell them
   apart: percent come in steps of 0.39, the other in whole numbers, and above 100 it can only be the other. What was found
   is kept for the next drive (P.state/pedal_scale). Until it's certain it counts as percent. */
#define PEDAL_TOP_MS 20000      /* nobody holds it on the floor longer: then it's a car that says "nothing" with its highest number */
static pthread_mutex_t Q_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int scale; double over, raw, most; long long low_at; } Q = { 0, 0, -1, -1, -1 };  /* scale: 0 not known, 100, 255 */

static void pedal_file(char *b, int len) { snprintf(b, len, "%s/pedal_scale", P.state); }

void pedal_load(void) {
    char p[300], line[20] = "";
    pedal_file(p, sizeof p);
    int s = read_first_line(p, line, sizeof line) ? 0 : atoi(line);
    pthread_mutex_lock(&Q_lock);
    memset(&Q, 0, sizeof Q);
    Q.scale = s == 100 || s == 255 ? s : 0;
    Q.raw = Q.most = Q.low_at = -1;
    pthread_mutex_unlock(&Q_lock);
}

static void pedal_scale_is(int s) {
    char p[300], line[20];
    Q.scale = s;
    pedal_file(p, sizeof p);
    snprintf(line, sizeof line, "%d\n", s);
    write_atomic(p, line, 0644, 1);
    say("the accelerator pedal is told as %s", s == 100 ? "percent" : "0 to 255");
}

/* t: now_ms(). 0: not a reading */
int pedal_percent(double raw, long long t, double *pct) {
    int ok = 0;
    if (!(raw >= 0 && raw <= 255.5)) return 0;
    pthread_mutex_lock(&Q_lock);
    if (!Q.scale) {
        if (raw < 100 && fabs(raw - lround(raw)) > 0.05) pedal_scale_is(100);
        else if (raw > 100.5 && raw < 254.5) {
            if (Q.over && raw != Q.over) pedal_scale_is(255);       /* twice, and not the same: no stray number */
            Q.over = raw;
        }
    }
    double top = Q.scale == 255 ? 255 : 100, v = raw >= top ? 100 : raw * 100 / top;
    Q.raw = raw;
    if (raw > Q.most) Q.most = raw;
    if (v < 99.5) Q.low_at = t;
    if (Q.low_at >= 0 && t - Q.low_at < PEDAL_TOP_MS) { ok = 1; *pct = v; }
    pthread_mutex_unlock(&Q_lock);
    return ok;
}

/* "pedal.accel 12.5"; "-" and anything else: none */
int parse_pedal_reply(const char *b, double *raw) {
    const char *p = strstr(b, "pedal.accel ");
    if (!p) return 0;
    p += 12;
    char *e;
    double v = strtod(p, &e);
    if (e == p || !(v >= 0 && v <= 255.5)) return 0;
    *raw = v;
    return 1;
}

int read_pedal(double *pct) {
    char b[128];
    double raw;
    return vehicle_read("pedal.accel", b, sizeof b) && parse_pedal_reply(b, &raw) && pedal_percent(raw, now_ms(), pct);
}

/* the number now, the highest since the service started, and what they count as */
void pedal_told(char *b, int len) {
    pthread_mutex_lock(&Q_lock);
    if (Q.most < 0) snprintf(b, len, "none");
    else snprintf(b, len, "%.1f most %.1f of %s", Q.raw, Q.most, Q.scale == 100 ? "100" : Q.scale == 255 ? "255" : "?");
    pthread_mutex_unlock(&Q_lock);
}
