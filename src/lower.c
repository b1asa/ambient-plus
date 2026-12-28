/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The lower light of cars that have two (the Ioniq 6: low in the doors, apart from the upper one in the doors and the
 * dashboard). The light service doesn't know it: its colour is one of the owner's vehicle settings, which the lamp's helper
 * reads and sets (LowerLight). It shows what the upper light shows, at most every LOWER_MS and within the same number of
 * commands a second for both. The brightness is one for both. A car with one light says so when asked, and is sent nothing.
 */
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
#include "ambientd.h"

#define LOWER_MS 190            /* least time between two of its colours: five a second */
#define LOWER_WAIT_MS 300       /* one that has waited this long goes before the upper light's next */
#define LOWER_SETTLE_MS 3000    /* after giving it back, the car may still tell ours for a moment */
#define USM_SERVICE "com.hkmc.micom.usm"
#define TWO_COLOURS 2           /* the owner's setting "one colour" (1) or "two colours" (2) */
#define WITH_SPEED 2            /* the owner's setting: brightness follows the speed, off (1) or on (2) */

static int n_colour, n_colours, n_speed;    /* the calls' numbers in this car, as the helper found them, for service call */
static int ours;                            /* it shows a colour of ours */
static int want[3], sent[3];                /* sent[0] < 0: none yet */
static long long sent_at, since, gave_at;
static Lower gave;
static char heard[80] = "";                 /* the car's last answer, for the report */

/* one call, through the helper, else through `service call`. -1: neither can */
static int tell(const char *what, int number, const int *v, int n, int confirm) {
    char line[80], a[5][12];
    int l = snprintf(line, sizeof line, "%s", what);
    for (int i = 0; i < n; i++) l += snprintf(line + l, sizeof line - l, " %d", v[i]);
    snprintf(line + l, sizeof line - l, "%s\n", confirm ? " sync" : "");
    if (!helper_ask(line, confirm, NULL, NULL, 0)) { change_note(); return 0; }
    if (!number) return -1;
    change_note();
    char *argv[16] = { P.service, "call", USM_SERVICE };
    int k = 3;
    snprintf(a[0], sizeof a[0], "%d", number);
    argv[k++] = a[0];
    if (n == 3) { argv[k++] = "i32"; argv[k++] = "2"; }     /* a colour of its own */
    for (int i = 0; i < n; i++) { snprintf(a[i + 1], sizeof a[0], "%d", v[i]); argv[k++] = "i32"; argv[k++] = a[i + 1]; }
    argv[k] = NULL;
    call_service(argv, confirm);
    return 0;
}

/* 1: this car has one, and o is what it's set to */
int lower_read(Lower *o) {
    int v[9], n;
    memset(o, 0, sizeof *o);
    heard[0] = 0;
    if (g_dry || helper_ask("low? sync\n", 1, "lower ", heard, sizeof heard)) return 0;
    n = sscanf(heard, "%d %d %d %d %d %d %d %d %d", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7], &v[8]);
    if (n < 9 || (v[0] <= 0 && v[1] <= 0)) return 0;
    for (int i = 3; i < 6; i++) if (v[i] < 0 || v[i] > 65535) return 0;
    n_colour = v[6]; n_colours = v[7]; n_speed = v[8];
    *o = (Lower){ 1, v[1], v[2], v[3], v[4], v[5] };
    if (!ours && gave_at && now_ms() - gave_at < LOWER_SETTLE_MS && o->r == sent[0] && o->g == sent[1] && o->b == sent[2]) *o = gave;
    return 1;
}

const char *lower_heard(void) { return heard; }
int lower_is_ours(void) { return ours; }

static void send_want(int confirm) {
    tell("low", n_colour, want, 3, confirm);
    memcpy(sent, want, sizeof sent);
    sent_at = now_ms();
}

/* the upper light has just been sent this colour: the lower one gets it from lower_tick, or right now when confirmed */
void lower_follow(int r, int g, int b, int confirm) {
    if (!base.valid || !base.low.valid) return;
    if (!ours) {
        static const int own = TWO_COLOURS, off = 1;
        if (base.low.speed == WITH_SPEED) tell("lowspeed", n_speed, &off, 1, 0);
        if (base.low.colours != TWO_COLOURS) tell("lowcolours", n_colours, &own, 1, 0);
        ours = 1;
        sent[0] = -1;
        sent_at = gave_at = 0;
        say("this car has a lower light too: it follows");
    }
    if (!memcmp(want, sent, sizeof want)) since = now_ms();
    want[0] = r; want[1] = g; want[2] = b;
    if (confirm) send_want(1);
}

/* t: the clock the rate guard is counting on. late: only one that has waited too long */
void lower_tick(long long t, int late) {
    if (!ours || !memcmp(want, sent, sizeof want) || pending_pid) return;
    long long now = now_ms();
    if (now - sent_at < LOWER_MS || (late && now - since < LOWER_WAIT_MS) || !rate_ok(t, late || gauge_mode())) return;     /* the gauges have no beats to keep room for */
    send_want(0);
    rate_note(t);
}

/* as the owner has it, without waiting for the car: lower_done does. -1: it couldn't be told */
int lower_give_back(const Owner *o) {
    if (g_dry || !o->low.valid) { ours = 0; return 0; }
    if (ours) { gave = o->low; gave_at = now_ms(); }
    ours = 0;
    const Lower *l = &o->low;
    int c[3] = { l->r, l->g, l->b }, r;
    /* it had none of its own, or the upper light's, which is known in full (the car's presets carry more than 8 bits) */
    if ((!c[0] && !c[1] && !c[2]) || (c[0] == (o->r & 255) && c[1] == (o->g & 255) && c[2] == (o->b & 255))) {
        c[0] = o->r; c[1] = o->g; c[2] = o->b;
    }
    r = tell("low", n_colour, c, 3, 0);
    if (l->colours >= 0) r |= tell("lowcolours", n_colours, &l->colours, 1, 0);
    if (l->speed > 0) r |= tell("lowspeed", n_speed, &l->speed, 1, 0);
    return r;
}

/* waits until the car has taken what the lower light was sent, though not for long. -1: it didn't answer */
int lower_done(const Owner *o) {
    if (g_dry || !o->low.valid) return 0;
    char b[sizeof heard] = "";
    if (helper_ask("low? sync\n", 1, "lower ", b, sizeof b)) { wait_pending(); return 0; }     /* it went through service call */
    return b[0] == '-' ? -1 : 0;
}
