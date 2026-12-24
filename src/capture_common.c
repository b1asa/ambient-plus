/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Is music playing on the capture link's playback side, and at which rate (from /proc, on any build). */
#include <stdio.h>
#include <string.h>
#include "ambientd.h"

static int read_small(const char *path, char *buf, int len) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = 0;
    return 0;
}

/* what the link's playback side is doing: its rate, 0 when it isn't running, -1 when it runs at a rate not known here */
static int link_rate(int card, int device) {
    char p[160], b[1024];
    snprintf(p, sizeof p, "%s/card%d/pcm%dp/sub0/status", P.asound, card, device);
    if (read_small(p, b, sizeof b) || !strstr(b, "RUNNING")) return 0;
    snprintf(p, sizeof p, "%s/card%d/pcm%dp/sub0/hw_params", P.asound, card, device);
    if (read_small(p, b, sizeof b)) return 0;
    char *r = strstr(b, "rate: ");
    int rate = 0;
    if (!r) return 0;       /* closed between the two looks */
    if (sscanf(r + 6, "%d", &rate) != 1) return -1;
    return rate > 0 ? rate : -1;
}

/* CarPlay plays at 48 kHz, Android's own mixer at 44.1 kHz; Siri and calls switch the link to 24 or 16 kHz */
int music_rate(int card, int device) {
    int r = link_rate(card, device);
    return r == 48000 || r == 44100 ? r : 0;
}

int voice_on_link(int card, int device) {
    int r = link_rate(card, device);
    return r == 24000 || r == 16000 || r == 8000;
}

/* for the report: a car may play its music over another link than the one listened to */
int sound_links(char *playing, int len) {
    int links = 0;
    playing[0] = 0;
    for (int card = 0; card < 4; card++)
        for (int device = 0; device < 32; device++) {
            char p[200], b[256];
            snprintf(p, sizeof p, "%s/card%d/pcm%dp/sub0/status", P.asound, card, device);
            if (read_small(p, b, sizeof b)) continue;
            links++;
            int r = link_rate(card, device);
            size_t n = strlen(playing);
            if (r) snprintf(playing + n, len - n, "%s%d:%d@%d", n ? "," : "", card, device, r);
        }
    return links;
}
