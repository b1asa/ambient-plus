/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Mac build (--analyze, the tests): no ALSA, so no loopback switch and no capture device. */
#include <stdio.h>
#include "ambientd.h"

int loopback_set(int card, const char *name, int on) {
    say("loopback switch %s on card %d: no mixer in this build", name, card);
    (void)on;
    return -1;
}
int loopback_get(int card, const char *name) { (void)card; (void)name; return -1; }
void loopback_list(int card, FILE *out) { fprintf(out, "mixer of card %d: none in this build\n", card); }
cap_t *cap_open(int card, int device, int rate, char *err, int errlen) {
    (void)card; (void)device; (void)rate;
    snprintf(err, errlen, "no capture in this build");
    return NULL;
}
int cap_start(cap_t *c) { (void)c; return -1; }
int cap_wait(cap_t *c, int ms) { (void)c; (void)ms; return 0; }
int cap_read(cap_t *c, short *buf, int frames, char *err, int errlen) { (void)c; (void)buf; (void)frames; snprintf(err, errlen, "no capture"); return -1; }
void cap_recover(cap_t *c) { (void)c; }
void cap_close(cap_t *c) { (void)c; }
