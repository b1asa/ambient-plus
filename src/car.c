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
            int known = speed_now >= 0;
            if (known != was) { say("Night Drive: %s", known ? "speed readings coming in" : "no speed reading: the low-speed colour"); was = known; }
            if (known) {
                char b[48];
                double s = speed_now;
                int n = snprintf(b, sizeof b, "speed %.2f %d\n", speed_in_kmh() ? s : s / KMH_PER_MPH, speed_wheel_index(s));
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
int gauge_walk(double v, double lo, double hi, int a, int b) {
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
    return path[(int)lround(x * (n - 1))];
}

int speed_in_kmh(void) { return !strcmp(C.speed_unit, "kmh") || (!strcmp(C.speed_unit, "auto") && car_unit == 1); }
int eff_in_km(void) { return !strcmp(C.eff_unit, "km") || (!strcmp(C.eff_unit, "auto") && car_unit == 1); }

int speed_wheel_index(double kmh) {
    double f = speed_in_kmh() ? 1 : KMH_PER_MPH;
    return gauge_walk(kmh, C.speed_low * f, C.speed_high * f, C.speed_color_low, C.speed_color_high);
}

/* regeneration (below 0 kW) gets its own stretch of colours */
int power_wheel_index(double kw) {
    double zero = 0 < C.power_low ? C.power_low : 0 > C.power_high ? C.power_high : 0;
    if (kw <= zero) return gauge_walk(kw, C.power_low, zero, C.power_color_low, C.power_color_zero);
    return gauge_walk(kw, zero, C.power_high, C.power_color_zero, C.power_color_high);
}
