/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Album art from the head unit's own players (USB, Bluetooth, apps): this keeps a small helper running (the app's
 * PlayerArt, started like the lamp's) that Android tells which song plays. The helper hands the cover to the app, where
 * art.c finds it like any other. It runs only when the owner turned "players_art" on in HMG-API (it's off until then),
 * and only while a music mode takes its colours from album art. It ends when its stdin closes, so it never outlives the
 * service. On NEMESIS the switch is in the app's own Settings.
 *
 * CarPlay's and Android Auto's covers come to the app by themselves. On NEMESIS its PhoneArt has to be running for that:
 * covers_ask has the lamp's helper start it, and again every minute, as it ends by itself 5 minutes after the last time.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include "ambientd.h"

#define PLAYERS_CLASS "ambientplus.app.PlayerArt"
#define LOOK_MS 2000            /* between looks at the setting */
#define END_MS 5000             /* a helper told to end gets this long */
#define TRIES 5                 /* a helper that ends by itself is started again, this often in all */
#define LINES 200               /* of the helper's in the log, for one run of the service */

static struct {
    pid_t pid; int wr, rd, len; char buf[256];
    long long looked, ending;   /* ending: when it was told to end; 0 while it should run */
    long long again;            /* not started before this */
    int on, ended, lines;
} H = { .wr = -1, .rd = -1, .looked = -LOOK_MS };

/* the owner's choice on Ambient+'s page in HMG-API: off unless the file says true (only what differs from the default
   is sure to be in it) */
static int turned_on(void) {
    if (P.nemesis) return C.players_art;
    char path[200], b[2048];
    snprintf(path, sizeof path, "%s/settings/ambient-plus.json", P.hmgapi);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f);
    fclose(f);
    b[n] = 0;
    char *v = strstr(b, "\"players_art\"");
    if (!v) return 0;
    v += strlen("\"players_art\"");
    v += strspn(v, " \t\r\n:");
    return !strncmp(v, "true", 4);
}

static void hang_up(void) {
    if (H.wr >= 0) close(H.wr);
    if (H.rd >= 0) close(H.rd);
    H.wr = H.rd = -1;
    H.len = 0;
}

static void tell(char *line) {
    for (char *c = line; *c; c++) if ((unsigned char)*c < 32 || *c == 127) *c = ' ';
    if (line[0] && H.lines++ < LINES) say("players' album art: %s", line);
}

static void listen_to_it(void) {
    char c[256];
    ssize_t r;
    while (H.rd >= 0 && (r = read(H.rd, c, sizeof c)) > 0) {
        for (ssize_t i = 0; i < r; i++) {
            if (c[i] != '\n' && H.len < (int)sizeof H.buf - 1) { H.buf[H.len++] = c[i]; continue; }
            if (c[i] != '\n') continue;     /* the rest of a line too long */
            H.buf[H.len] = 0;
            H.len = 0;
            tell(H.buf);
        }
    }
}

static void start(void) {
    int to, from;
    pid_t p = app_class_start(PLAYERS_CLASS, NULL, &to, &from, NULL, NULL);
    if (!p) { H.ended = TRIES; return; }        /* it can't run here */
    if (p < 0) { H.again = now_ms() + 60000; return; }
    H.pid = p; H.wr = to; H.rd = from; H.len = 0; H.ending = 0;
    fcntl(H.rd, F_SETFL, fcntl(H.rd, F_GETFL) | O_NONBLOCK);
}

/* asks it to end: it takes its cover back first */
void players_stop(void) {
    if (H.pid <= 0 || H.ending) return;
    H.ending = now_ms();
    if (H.wr >= 0) { close(H.wr); H.wr = -1; }
}

int players_reaped(pid_t pid) {
    if (pid <= 0 || pid != H.pid) return 0;
    listen_to_it();
    hang_up();
    H.pid = 0;
    if (!H.ending) {
        H.ended++;
        H.again = now_ms() + 60000;
        if (H.ended >= TRIES) say("players' album art: the helper keeps ending; off until the service starts again");
    }
    H.ending = 0;
    return 1;
}

#define COVERS_MS 60000
static void covers_ask(long long now) {
    static long long next;
    if (now < next && next - now <= COVERS_MS) return;
    next = now + (car_link_tell("covers") ? 5000 : COVERS_MS);
}

/* with every art_poll */
void players_tick(void) {
    long long now = now_ms();
    listen_to_it();
    if (now - H.looked >= LOOK_MS || now < H.looked) { H.looked = now; H.on = turned_on(); }
    int want = C.enabled && C.art_colors && !gauge_mode() && !effect_mode();
    if (P.nemesis && want) covers_ask(now);
    want = want && H.on;
    if (H.pid > 0) {
        if (!want) players_stop();
        if (H.ending && now - H.ending > END_MS) kill(H.pid, SIGKILL);     /* reap() collects it */
        return;
    }
    if (want && H.ended < TRIES && now >= H.again) start();
}
