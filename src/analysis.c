/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * What the music modes hear, one 512-frame block at a time: loudness, beats in a low band, the energy of each
 * spectrum band, and the loudness reference the brightness follows. The numerics (and where they are
 * single precision) are fixed on purpose: the lamp commands for the reference songs depend on them.
 */
#include <math.h>
#include <string.h>
#include "ambientd.h"

static float hann[NFFT];
static int hann_ready;

static void hann_make(void) {
    for (int i = 0; i < NFFT; i++) {
        float x = 2.0f * (float)M_PI * (float)i / (float)(NFFT - 1);
        hann[i] = 0.5f - 0.5f * cosf(x);
    }
    hann_ready = 1;
}

/* in place, radix 2, float: bit-reversed order first, then butterflies of growing length */
static void fft(float *re, float *im) {
    for (int i = 1, j = 0; i < NFFT; i++) {
        int bit = NFFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (int len = 2; len <= NFFT; len <<= 1) {
        double ang = -2.0 * M_PI / len;
        float sr = (float)cos(ang), si = (float)sin(ang);
        int half = len / 2;
        for (int s = 0; s < NFFT; s += len) {
            float wr = 1.0f, wi = 0.0f;
            for (int k = 0; k < half; k++) {
                int a = s + k, b = a + half;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                float nr = wr * sr - wi * si;
                wi = wr * si + wi * sr;
                wr = nr;
            }
        }
    }
}

static double band_energy(const Ana *a, int lo_hz, int hi_hz) {
    double bin = a->rate / (double)NFFT;
    int k0 = (int)ceil(lo_hz / bin), k1 = (int)floor(hi_hz / bin);
    if (k0 < 1) k0 = 1;
    if (k1 > NFFT / 2 - 1) k1 = NFFT / 2 - 1;
    double e = 0;
    for (int k = k0; k <= k1; k++) e += (double)a->re[k] * a->re[k] + (double)a->im[k] * a->im[k];
    return e / ((double)NFFT * NFFT);
}

static double energy_db(double e) { return e > 1e-14 ? 10 * log10(e) : -140; }

void ana_init(Ana *a, int rate) {
    if (!hann_ready) hann_make();
    memset(a, 0, sizeof *a);
    a->rate = rate;
    a->block_ms = 1000.0 * FRAMES / rate;
    a->last_beat = -100000;
    a->sel = -1;
    a->ref_db = -30;
    a->ref16 = 50;
}

Frame ana_block(Ana *a, const short *pcm, int frames, long long t) {
    Frame f = { 0, 0, 0, 0, 1 };
    double sum = 0;
    if (frames > NFFT) frames = NFFT;
    memmove(a->ring, a->ring + frames, (NFFT - frames) * sizeof(float));
    float *dst = a->ring + NFFT - frames;
    for (int i = 0; i < frames; i++) {
        int l = pcm[2 * i], r = pcm[2 * i + 1];
        if (l || r) f.zero = 0;
        float x = (float)(l + r) / 65536.0f;
        dst[i] = x;
        sum += (double)x * x;
    }
    a->filled = a->filled + frames > NFFT ? NFFT : a->filled + frames;
    f.rms = sqrt(sum / (frames > 0 ? frames : 1));
    f.db = f.rms > 1e-9 ? 20 * log10(f.rms) : -120;

    for (int i = 0; i < NFFT; i++) { a->re[i] = a->ring[i] * hann[i]; a->im[i] = 0; }
    fft(a->re, a->im);

    /* beats: the low band's energy, fast against its running average */
    double eb = band_energy(a, C.beat_low_hz, C.beat_high_hz);
    a->fast = eb > a->fast ? eb : 0.5 * a->fast + 0.5 * eb;
    double coef = a->block_ms / C.beat_avg_ms;
    if (t < 1500) { coef *= 4; if (coef > 0.5) coef = 0.5; }
    if (a->slow <= 0) a->slow = eb;
    f.ratio = a->slow > 1e-14 ? a->fast / a->slow : 0;
    if (f.db > C.silence_db && f.ratio * 100 > C.sensitivity && t - a->last_beat >= C.min_beat_ms) {
        f.beat = 1;
        a->last_beat = t;
    }
    a->slow += coef * (eb - a->slow);

    /* spectrum bands: smoothed, boosted; the current one gives way only to a clearly stronger one */
    double sc = C.band_smoothing_ms ? a->block_ms / (a->block_ms + C.band_smoothing_ms) : 1;
    int best = 0;
    for (int i = 0; i < C.nbands; i++) {
        double e = band_energy(a, C.band[i].lo, C.band[i].hi) * C.band[i].boost;
        a->sm[i] += sc * (e - a->sm[i]);
        a->bdb[i] = energy_db(a->sm[i]);
        if (a->sm[i] > a->sm[best]) best = i;
    }
    if (C.nbands) {
        if (a->sel < 0 || a->sel >= C.nbands) a->sel = best;
        else if (a->sm[best] > a->sm[a->sel] * (1 + C.switch_margin / 100.0)) a->sel = best;
    }

    /* the loudness the brightness is measured against */
    if (f.db > C.silence_db) a->ref_db += (a->block_ms / 4000) * (f.db - a->ref_db);
    double r16 = f.rms * 32768;
    a->ref16 += (0.025 * a->block_ms / 128) * ((r16 > 20 ? r16 : 20) - a->ref16);
    return f;
}

/* the UI level for a block's loudness */
int ana_level(const Ana *a, double db) {
    if (db <= C.silence_db) return C.bright_min;
    int lv;
    if (!strcmp(C.brightness_curve, "repo")) {
        double r16 = pow(10, db / 20) * 32768;
        lv = (int)lround(4 + 3 * log2(r16 / (a->ref16 > 20 ? a->ref16 : 20)));
    } else {
        double x = 0.5 + (db - a->ref_db) / (2.0 * C.loudness_range_db);
        if (x < 0) x = 0;
        if (x > 1) x = 1;
        lv = (int)lround(C.bright_min + x * (C.bright_max - C.bright_min));
    }
    return lv < C.bright_min ? C.bright_min : lv > C.bright_max ? C.bright_max : lv;
}
