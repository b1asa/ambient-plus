/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The car: the mixer switch that copies what goes to the speakers back into the link's capture side, and that
 * capture device (tinyalsa). Card 0, device 2 (I2S_3) carries CarPlay's media at 48 kHz.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <tinyalsa/asoundlib.h>
#include "ambientd.h"

struct cap { struct pcm *pcm; };

static struct mixer_ctl *find_switch(struct mixer *m, const char *name) {
    struct mixer_ctl *c = mixer_get_ctl_by_name(m, name);
    if (!c) return NULL;
    /* a guard: only a boolean switch named like a loopback is ever touched */
    if (mixer_ctl_get_type(c) != MIXER_CTL_TYPE_BOOL || !strstr(mixer_ctl_get_name(c), "Tx to Rx")) return NULL;
    return c;
}

int loopback_set(int card, const char *name, int on) {
    struct mixer *m = mixer_open(card);
    if (!m) { say("loopback: mixer of card %d won't open", card); return -1; }
    struct mixer_ctl *c = find_switch(m, name);
    if (!c) { say("loopback: no boolean switch \"%s\" with \"Tx to Rx\" in its name: nothing changed", name); mixer_close(m); return -1; }
    int ok = mixer_ctl_set_value(c, 0, on ? 1 : 0) == 0;
    int now = mixer_ctl_get_value(c, 0);
    say("loopback: %s set to %d: %s (reads %d)", mixer_ctl_get_name(c), on ? 1 : 0, ok ? "ok" : "FAILED", now);
    mixer_close(m);
    return ok && now == (on ? 1 : 0) ? 0 : -1;
}

int loopback_get(int card, const char *name) {
    struct mixer *m = mixer_open(card);
    if (!m) return -1;
    struct mixer_ctl *c = find_switch(m, name);
    int v = c ? mixer_ctl_get_value(c, 0) != 0 : -1;
    mixer_close(m);
    return v;
}

/* names and values only: nothing is changed */
void loopback_list(int card, FILE *out) {
    struct mixer *m = mixer_open(card);
    if (!m) { fprintf(out, "mixer of card %d: won't open\n", card); return; }
    unsigned n = mixer_get_num_ctls(m), shown = 0;
    for (unsigned i = 0; i < n; i++) {
        struct mixer_ctl *c = mixer_get_ctl(m, i);
        const char *name = c ? mixer_ctl_get_name(c) : NULL;
        if (!name || !strstr(name, "oopback")) continue;
        shown++;
        if (mixer_ctl_get_type(c) == MIXER_CTL_TYPE_BOOL) fprintf(out, "switch: %s = %d\n", name, mixer_ctl_get_value(c, 0));
        else fprintf(out, "control: %s (%s)\n", name, mixer_ctl_get_type_string(c));
    }
    fprintf(out, "mixer of card %d: %u controls, %u named loopback\n", card, n, shown);
    mixer_close(m);
}

cap_t *cap_open(int card, int device, int rate, char *err, int errlen) {
    static struct cap one;
    struct pcm_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.channels = 2; cfg.rate = rate; cfg.period_size = FRAMES; cfg.period_count = 16; cfg.format = PCM_FORMAT_S16_LE;
    struct pcm *p = pcm_open(card, device, PCM_IN, &cfg);
    if (!p || !pcm_is_ready(p)) {
        snprintf(err, errlen, "%s", p ? pcm_get_error(p) : "no memory");
        if (p) pcm_close(p);
        return NULL;
    }
    one.pcm = p;
    return &one;
}

int cap_start(cap_t *c) { return pcm_start(c->pcm); }
int cap_wait(cap_t *c, int ms) { int r = pcm_wait(c->pcm, ms); return r > 0 ? 1 : r == 0 ? 0 : -1; }

int cap_read(cap_t *c, short *buf, int frames, char *err, int errlen) {
    int r = pcm_readi(c->pcm, buf, frames);
    if (r >= 0) return 0;
    snprintf(err, errlen, "%s", pcm_get_error(c->pcm));
    return -1;
}

void cap_recover(cap_t *c) { pcm_prepare(c->pcm); pcm_start(c->pcm); }
void cap_close(cap_t *c) { if (c && c->pcm) { pcm_close(c->pcm); c->pcm = NULL; } }
