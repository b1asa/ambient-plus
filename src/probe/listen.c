/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ap-listen: what a capture device hears, for probing a head unit by hand over adb. Not part of the mod.
 *   ap-listen DEVICE SECONDS [RATE=48000] [CHANNELS=2] [CARD=0]
 * Every 100 ms: the time, each channel's RMS level in dBFS (-120 for silence), a bass level (the mono mix through a
 * one-pole low-pass at about 150 Hz), the largest sample and how many samples weren't zero. Lines start "LISTEN".
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tinyalsa/asoundlib.h>

static double dbfs(double sum_sq, unsigned n) {
    if (n == 0 || sum_sq <= 0) return -120;
    double rms = sqrt(sum_sq / n) / 32768.0;
    double db = 20 * log10(rms);
    return db < -120 ? -120 : db;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s DEVICE SECONDS [RATE=48000] [CHANNELS=2] [CARD=0]\n", argv[0]);
        return 2;
    }
    unsigned device = atoi(argv[1]), seconds = atoi(argv[2]);
    unsigned rate = argc > 3 ? atoi(argv[3]) : 48000, ch = argc > 4 ? atoi(argv[4]) : 2, card = argc > 5 ? atoi(argv[5]) : 0;
    if (ch < 1) ch = 1;
    struct pcm_config cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.channels = ch; cfg.rate = rate; cfg.period_size = 1024; cfg.period_count = 4; cfg.format = PCM_FORMAT_S16_LE;
    struct pcm *p = pcm_open(card, device, PCM_IN, &cfg);
    if (!p || !pcm_is_ready(p)) {
        printf("LISTEN card %u device %u rate %u channels %u: won't open: %s\n", card, device, rate, ch,
               p ? pcm_get_error(p) : "no memory");
        if (p) pcm_close(p);
        return 1;
    }
    printf("LISTEN card %u device %u rate %u channels %u: open\n", card, device, rate, ch);
    unsigned win = rate / 10, shown = ch > 8 ? 8 : ch;
    short *buf = malloc((size_t)win * ch * sizeof *buf);
    if (!buf) { pcm_close(p); return 1; }
    double k = 1 - exp(-2 * M_PI * 150.0 / rate), low = 0;
    for (unsigned w = 0; w < seconds * 10; w++) {
        if (pcm_readi(p, buf, win) < 0) { printf("LISTEN read failed: %s\n", pcm_get_error(p)); break; }
        double sq[8] = {0}, bass = 0;
        int peak = 0; unsigned nonzero = 0;
        for (unsigned i = 0; i < win; i++) {
            double mono = 0;
            for (unsigned c = 0; c < ch; c++) {
                int s = buf[i * ch + c];
                if (c < 8) sq[c] += (double)s * s;
                if (abs(s) > peak) peak = abs(s);
                if (s) nonzero++;
                mono += s;
            }
            low += k * (mono / ch - low);
            bass += low * low;
        }
        printf("LISTEN %04u ms", w * 100);
        for (unsigned c = 0; c < shown; c++) printf(" ch%u %.1f", c, dbfs(sq[c], win));
        printf(" bass %.1f peak %d nonzero %u\n", dbfs(bass, win), peak, nonzero);
        fflush(stdout);
    }
    free(buf);
    pcm_close(p);
    return 0;
}
