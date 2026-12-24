/* Off-car tests of the Auto mode's engine (src/auto.c): tempo and beats on click tracks, colours, silence, limits,
   telling a voice from other sounds.
   cc -O1 -Wall -Wextra -o build/test_auto test/test_auto.c -lm && build/test_auto */
#include "../src/auto.c"
#include "../src/artpal.c"
#include "../src/wheels.h"
#include <stdio.h>
#include <stdlib.h>

static int fails, checks;
#define EXPECT(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define NFFT 2048
#define HOP 512
#define RATE 48000
static float win[NFFT];

/* In-place complex FFT of NFFT points (radix 2, decimation in time); bit-reversal and twiddle tables made once. */
static void fft(float *re, float *im) {
    static int rev[NFFT], ready;
    static float tc[NFFT / 2], ts[NFFT / 2];
    if (!ready) {
        int bits = 0;
        while ((1 << bits) < NFFT) bits++;
        for (int k = 0; k < NFFT; k++) {
            int r = 0;
            for (int b = 0; b < bits; b++) r |= ((k >> b) & 1) << (bits - 1 - b);
            rev[k] = r;
        }
        for (int k = 0; k < NFFT / 2; k++) { tc[k] = (float)cos(2 * M_PI * k / NFFT); ts[k] = (float)-sin(2 * M_PI * k / NFFT); }
        ready = 1;
    }
    for (int k = 0; k < NFFT; k++)
        if (k < rev[k]) {
            float t = re[k]; re[k] = re[rev[k]]; re[rev[k]] = t;
            t = im[k]; im[k] = im[rev[k]]; im[rev[k]] = t;
        }
    for (int half = 1; half < NFFT; half *= 2) {
        int stride = NFFT / (2 * half);
        for (int base = 0; base < NFFT; base += 2 * half)
            for (int k = 0; k < half; k++) {
                float c = tc[k * stride], sn = ts[k * stride];
                int p = base + k, q = p + half;
                float xr = re[q] * c - im[q] * sn, xi = re[q] * sn + im[q] * c;
                re[q] = re[p] - xr; im[q] = im[p] - xi;
                re[p] += xr; im[p] += xi;
            }
    }
}

static unsigned char pale[64];
static void setup(Auto *a) {
    for (int i = 0; i < 64; i++) { int m = KIA_R[i] < KIA_G[i] ? KIA_R[i] : KIA_G[i]; if (KIA_B[i] < m) m = KIA_B[i]; pale[i] = m > 150; }
    auto_init(a, 1000.0 * HOP / RATE, NFFT, RATE, 40, -55, KIA_R, KIA_G, KIA_B, pale);
}

/* a click track: a kick (falling sine) on every beat, a hat between; amp 0 = silence. Fills `out` with what the
   engine says each step; returns the steps run */
typedef struct { int beats; long long beat_t[2000]; int section; double bpm_end; double level_min, level_max, late_min, late_max; int idx_changes; int bad; } Run;
static void run(Auto *a, double bpm, double secs, double amp, Run *r) {
    static float ring[NFFT], re[NFFT], im[NFFT];
    memset(ring, 0, sizeof ring);
    long long total = (long long)(secs * RATE), s = 0;
    double sp = 60.0 / bpm;
    int last_idx = -1;
    r->level_min = 1; r->level_max = 0; r->late_min = 1; r->late_max = 0;
    while (s + HOP <= total) {
        memmove(ring, ring + HOP, sizeof(float) * (NFFT - HOP));
        double e = 0;
        for (int i = 0; i < HOP; i++) {
            double t = (double)(s + i) / RATE, ph = fmod(t, sp), x = 0;
            if (amp > 0) {
                x += amp * sin(2 * M_PI * (50 + 80 * exp(-ph * 30)) * ph) * exp(-ph * 9);
                double h = fmod(t + sp / 2, sp);
                x += amp * 0.15 * ((rand() / (double)RAND_MAX) * 2 - 1) * exp(-h * 80);
            }
            ring[NFFT - HOP + i] = (float)x; e += x * x;
        }
        double db = e > 0 ? 10 * log10(e / HOP) : -120;
        for (int i = 0; i < NFFT; i++) { re[i] = ring[i] * win[i]; im[i] = 0; }
        fft(re, im);
        AutoOut o = auto_frame(a, re, im, db);
        long long ms = s * 1000 / RATE;
        if (o.beat && r->beats < 2000) r->beat_t[r->beats++] = ms;
        if (o.section) r->section++;
        if (o.level != o.level || o.level < 0 || o.level > 1 || o.idx < 0 || o.idx > 63) r->bad++;
        /* a fade's next step lies between where the light is and where it rests, never above */
        if (o.ahead > o.level + 1e-9 || o.ahead < fmin(o.rest, o.level) - 1e-9 || o.rest < 0 || o.rest > 1) r->bad++;
        if (ms > 8000 && o.level < r->late_min) r->late_min = o.level;
        if (ms > 8000 && o.level > r->late_max) r->late_max = o.level;
        if (o.level < r->level_min) r->level_min = o.level;
        if (o.level > r->level_max) r->level_max = o.level;
        if (last_idx >= 0 && o.idx != last_idx) r->idx_changes++;
        last_idx = o.idx;
        s += HOP;
    }
    r->bpm_end = auto_bpm(a);
}

static void test_tempo(void) {
    double tempos[] = { 72, 90, 110, 124, 140, 160, 174 };
    for (unsigned k = 0; k < sizeof tempos / sizeof tempos[0]; k++) {
        static Auto a; setup(&a);
        AutoPalette p = { 3, { 1, 28, 45 }, { 500, 300, 200 }, 0 };
        auto_set_palette(&a, &p, -1);
        static Run r; memset(&r, 0, sizeof r);
        run(&a, tempos[k], 30, 0.5, &r);
        double bpm = r.bpm_end, want = tempos[k];
        /* the beat, or its half or double (a light pulsing at half time is still on the beat) */
        int ok = fabs(bpm - want) < 2 || fabs(bpm - want / 2) < 2 || fabs(bpm - want * 2) < 2;
        EXPECT(ok, "%.0f BPM click track: tempo %.1f", want, bpm);
        /* the beats it acted on: after the first 8 s, each within 70 ms (40 ms early on purpose) of a click, or of a
           click or a hat when it counts double time (the hats are the eighth notes) */
        double sp = 60000.0 / (fabs(bpm - want * 2) < 2 ? want * 2 : fabs(bpm - want / 2) < 2 ? want / 2 : want);
        int on = 0, n = 0;
        for (int i = 0; i < r.beats; i++) {
            if (r.beat_t[i] < 8000) continue;
            n++;
            double ph = fmod(r.beat_t[i] + 40, sp); if (ph > sp / 2) ph -= sp;
            if (fabs(ph) <= 70) on++;
        }
        EXPECT(n > 0 && on >= 0.9 * n, "%.0f BPM: %d of %d beats on a click", want, on, n);
        EXPECT(a.lock > 0.8, "%.0f BPM: beat lock %.2f", want, a.lock);
        EXPECT(!r.bad, "%.0f BPM: %d bad outputs", want, r.bad);
    }
}

static void test_silence(void) {
    static Auto a; setup(&a);
    auto_set_palette(&a, NULL, 22);
    static Run r; memset(&r, 0, sizeof r);
    run(&a, 120, 10, 0, &r);
    EXPECT(r.beats == 0, "silence: %d beats", r.beats);
    EXPECT(r.section == 0, "silence: %d sections", r.section);
    EXPECT(!r.bad, "silence: %d bad outputs", r.bad);
    EXPECT(r.level_max <= 0.25, "silence: brightness up to %.2f", r.level_max);
    EXPECT(r.idx_changes == 0, "silence: %d colour changes", r.idx_changes);
    /* music, then silence: after 3 s of it the tempo is forgotten (the next song starts afresh) */
    memset(&r, 0, sizeof r); run(&a, 124, 15, 0.5, &r);
    EXPECT(auto_bpm(&a) > 0, "music: no tempo");
    memset(&r, 0, sizeof r); run(&a, 124, 4, 0, &r);
    EXPECT(auto_bpm(&a) == 0, "after silence: tempo %.1f kept", auto_bpm(&a));
    EXPECT(a.tier == AUTO_SILENT, "after silence: tier %d", a.tier);
    EXPECT(a.idx == home_colour(&a), "after silence: colour #%d, not the main one #%d", a.idx, home_colour(&a));
}

/* songs back to back (CarPlay plays them so): after 1 s of silence the next song is heard afresh. Its tempo is found as
   fast as a first song's, the cover's colours are kept; a shorter gap (a click track's 0.5 s) keeps everything. */
static void test_next_song(void) {
    static Auto a; setup(&a);
    AutoPalette p = { 3, { 1, 28, 45 }, { 500, 300, 200 }, 0 };
    auto_set_palette(&a, &p, -1);
    static Run r; memset(&r, 0, sizeof r);
    run(&a, 124, 20, 0.5, &r);
    int pal_n = a.pal.n, ncyc = a.ncyc;
    memset(&r, 0, sizeof r); run(&a, 124, 1.2, 0, &r);
    EXPECT(auto_bpm(&a) == 0, "next song after 1.2 s of silence: the last song's tempo %.1f kept", auto_bpm(&a));
    EXPECT(a.pal.n == pal_n && a.ncyc == ncyc, "next song: the cover's colours not kept (%d of %d, cycle %d of %d)", a.pal.n, pal_n, a.ncyc, ncyc);
    memset(&r, 0, sizeof r); run(&a, 90, 5, 0.5, &r);
    double bpm = r.bpm_end;
    EXPECT(fabs(bpm - 90) < 2 || fabs(bpm - 45) < 2 || fabs(bpm - 180) < 2, "next song (90 BPM after 124): tempo %.1f after 5 s", bpm);
    EXPECT(!r.bad, "next song: %d bad outputs", r.bad);
    /* a gap shorter than a second: the same song (a click track, a stop in the music) */
    static Auto b; setup(&b);
    auto_set_palette(&b, &p, -1);
    memset(&r, 0, sizeof r); run(&b, 124, 20, 0.5, &r);
    double before = auto_bpm(&b);
    memset(&r, 0, sizeof r); run(&b, 124, 0.5, 0, &r);
    EXPECT(before > 0 && fabs(auto_bpm(&b) - before) < 0.5, "a 0.5 s gap: tempo %.1f, was %.1f", auto_bpm(&b), before);
}

static void test_colours(void) {
    static Auto a; setup(&a);
    /* the cover's colours, then a neighbour of one of them to make 4: the cycle starts on the main colour, shows it
       most, never repeats one twice running, and doesn't come back to it every other change */
    AutoPalette p = { 3, { 1, 28, 45 }, { 600, 250, 150 }, 0 };
    auto_set_palette(&a, &p, -1);
    EXPECT(a.pal.n == 4 && a.ncyc == AUTO_SEQ, "cover palette: n %d, cycle %d", a.pal.n, a.ncyc);
    EXPECT(a.pal.idx[0] == 1 && a.pal.idx[1] == 28 && a.pal.idx[2] == 45, "cover's colours not first: #%d #%d #%d",
           a.pal.idx[0], a.pal.idx[1], a.pal.idx[2]);
    for (int i = 0; i < 3; i++) EXPECT(de(&a, a.pal.idx[3], a.pal.idx[i]) >= 0.08, "neighbour #%d looks like #%d", a.pal.idx[3], a.pal.idx[i]);
    EXPECT(!pale[a.pal.idx[3]], "neighbour #%d is pale", a.pal.idx[3]);
    int cnt[8] = {0}, back = 0;
    for (int k = 0; k < a.ncyc; k++) {
        cnt[a.cyc[k]]++;
        if (k) EXPECT(a.cyc[k] != a.cyc[k - 1], "cycle repeats at %d", k);
        if (k > 1 && a.cyc[k] == a.cyc[k - 2]) back++;
    }
    EXPECT(a.cyc[0] == 0, "cycle starts on colour %d", a.cyc[0]);
    EXPECT(cnt[0] >= cnt[1] && cnt[1] >= cnt[2] && cnt[2] > 0 && cnt[3] > 0, "cycle counts %d %d %d %d", cnt[0], cnt[1], cnt[2], cnt[3]);
    EXPECT(back <= AUTO_SEQ / 3, "cycle goes back to the colour before last %d times in %d", back, AUTO_SEQ);
    EXPECT(a.idx == 1, "first colour #%d", a.idx);
    /* a new section: the main colours take turns first, and a section lands on the most different colour */
    a.scene = 1; build_cycle(&a);
    EXPECT(a.pal.idx[a.cyc[0]] == 28, "scene 1 starts on #%d", a.pal.idx[a.cyc[0]]);
    a.idx = 1; int c = contrast_colour(&a);
    double best = 0; for (int i = 0; i < a.pal.n; i++) if (de(&a, a.pal.idx[i], 1) > best) best = de(&a, a.pal.idx[i], 1);
    EXPECT(fabs(de(&a, c, 1) - best) < 1e-9, "contrast colour #%d isn't the most different", c);
    /* the same palette again changes nothing (no restart of the cycle mid-song) */
    a.cpos = 5; auto_set_palette(&a, &p, -1);
    EXPECT(a.cpos == 5, "same palette restarted the cycle");
    /* one colour from the cover: two companions next to it in hue, none pale, none the same */
    static Auto b; setup(&b);
    AutoPalette one = { 1, { 28 }, { 1000 }, 0 };
    auto_set_palette(&b, &one, -1);
    EXPECT(b.pal.n >= 2, "one-colour cover: %d colours", b.pal.n);
    for (int i = 1; i < b.pal.n; i++) {
        EXPECT(!pale[b.pal.idx[i]], "companion #%d is pale", b.pal.idx[i]);
        EXPECT(de(&b, b.pal.idx[i], 28) >= 0.05, "companion #%d looks like #28", b.pal.idx[i]);
        EXPECT(de(&b, b.pal.idx[i], 28) < 0.25, "companion #%d is far from #28 (%.2f)", b.pal.idx[i], de(&b, b.pal.idx[i], 28));
    }
    /* no cover: the owner's colour first, with companions */
    static Auto o; setup(&o);
    auto_set_palette(&o, NULL, 22);
    EXPECT(o.pal.n >= 3 && o.pal.idx[0] == 22, "own colour: n %d, first #%d", o.pal.n, o.pal.idx[0]);
    EXPECT(o.idx == 22, "own colour: shows #%d", o.idx);
    /* a palette from a different cover replaces it; the new colours come in on the next change. Two colours get two
       neighbours (Cherry Waves' cover gave two, and the light went A-B-A-B for five minutes) */
    AutoPalette two = { 2, { 5, 40 }, { 500, 500 }, 0 };
    auto_set_palette(&o, &two, -1);
    EXPECT(o.pal.n == 4 && o.pal.idx[0] == 5 && o.pal.idx[1] == 40, "new cover: n %d, first #%d #%d", o.pal.n, o.pal.idx[0], o.pal.idx[1]);
    for (int i = 2; i < o.pal.n; i++)
        EXPECT(fmin(de(&o, o.pal.idx[i], 5), de(&o, o.pal.idx[i], 40)) < 0.25, "neighbour #%d is near neither cover colour", o.pal.idx[i]);
    /* which colours were the cover's (the app shows the rest as added): 3 of 4, 1 of 3, 2 of 4; the owner's 1 */
    EXPECT(a.pal.given == 3 && b.pal.given == 1 && o.pal.given == 2, "given: %d %d %d", a.pal.given, b.pal.given, o.pal.given);
    static Auto q; setup(&q); auto_set_palette(&q, NULL, 22);
    EXPECT(q.pal.given == 1 && q.pal.n >= 3, "own colour: given %d of %d", q.pal.given, q.pal.n);
    /* a white (#35, 255,255,255) gets no companions here: a black-and-white cover comes with its own (artpal.c) */
    EXPECT(pale[35] && KIA_R[35] == 255 && KIA_G[35] == 255 && KIA_B[35] == 255, "#35 isn't the Kia wheel's white");
    static Auto w; setup(&w);
    AutoPalette white = { 1, { 35 }, { 1000 }, 0 };
    auto_set_palette(&w, &white, -1);
    EXPECT(w.pal.n == 1 && w.pal.idx[0] == 35 && w.pal.given == 1 && w.idx == 35, "white cover: n %d #%d given %d shows #%d",
           w.pal.n, w.pal.idx[0], w.pal.given, w.idx);
    int moved = 0; for (int k = 0; k < 20; k++) if (next_colour(&w) != 35 || contrast_colour(&w) != 35) moved = 1;
    EXPECT(!moved, "white cover: the colour moved off white");
    AutoPalette company = { 3, { 35, 61, 9 }, { 600, 250, 150 }, 1 };
    auto_set_palette(&w, &company, -1);
    EXPECT(w.pal.n == 3 && w.pal.given == 1 && w.pal.idx[0] == 35 && w.pal.idx[1] == 61 && w.pal.idx[2] == 9 && w.idx == 35,
           "white cover with its companions: n %d given %d, shows #%d", w.pal.n, w.pal.given, w.idx);
    int seen61 = 0, seen9 = 0; for (int k = 0; k < 40; k++) { int c = next_colour(&w); w.idx = c; seen61 |= c == 61; seen9 |= c == 9; }
    EXPECT(seen61 && seen9, "white cover: its companions never show (#61 %d, #9 %d)", seen61, seen9);
    /* mostly grey with a red title: white and the red, nothing added */
    AutoPalette wr = { 2, { 35, 22 }, { 850, 80 }, 0 };
    auto_set_palette(&w, &wr, -1);
    EXPECT(w.pal.n == 2 && w.pal.idx[0] == 35 && w.pal.idx[1] == 22 && w.pal.given == 2, "white + red: n %d #%d #%d given %d",
           w.pal.n, w.pal.idx[0], w.pal.idx[1], w.pal.given);
    /* the owner's own white, with no cover: white alone too */
    static Auto ow; setup(&ow); auto_set_palette(&ow, NULL, 35);
    EXPECT(ow.pal.n == 1 && ow.pal.idx[0] == 35 && ow.pal.given == 1, "own white: n %d #%d", ow.pal.n, ow.pal.idx[0]);
}

static void test_determinism(void) {
    static Auto a, b; static Run r1, r2;
    setup(&a); setup(&b);
    AutoPalette p = { 2, { 1, 28 }, { 600, 400 }, 0 };
    auto_set_palette(&a, &p, -1); auto_set_palette(&b, &p, -1);
    srand(3); memset(&r1, 0, sizeof r1); run(&a, 128, 12, 0.5, &r1);
    srand(3); memset(&r2, 0, sizeof r2); run(&b, 128, 12, 0.5, &r2);
    EXPECT(r1.beats == r2.beats && !memcmp(r1.beat_t, r2.beat_t, sizeof(long long) * r1.beats) && a.idx == b.idx,
          "two runs on the same sound differ");
}

/* Light timing moves the beats by what is set (either way, within half a beat); intensity changes how often the colour
   moves; both can change mid-song */
static void test_style(void) {
    static Auto a; static Run r0, r1, r2;
    setup(&a);
    auto_set_lead(&a, 999);  EXPECT(a.lead == (int)lround(AUTO_LEAD_MAX / a.hop_ms), "lead not capped: %d frames", a.lead);
    auto_set_lead(&a, -999); EXPECT(a.lead == (int)lround(AUTO_LEAD_MIN / a.hop_ms), "lead not floored: %d frames", a.lead);
    auto_set_intensity(&a, 7);  EXPECT(a.intensity == AUTO_DRIVING, "intensity 7 -> %d", a.intensity);
    auto_set_intensity(&a, -3); EXPECT(a.intensity == AUTO_SUBTLE, "intensity -3 -> %d", a.intensity);
    /* the same 120 BPM track at 0, +100 and -60 ms: the beats after 6 s, on average */
    int leads[3] = { 0, 100, -60 }; Run *rs[3] = { &r0, &r1, &r2 }; double mean[3];
    for (int k = 0; k < 3; k++) {
        setup(&a); auto_set_lead(&a, leads[k]);
        srand(5); memset(rs[k], 0, sizeof(Run)); run(&a, 120, 20, 0.5, rs[k]);
        double acc = 0; int n = 0;
        for (int i = 0; i < rs[k]->beats; i++) if (rs[k]->beat_t[i] > 6000) { acc += fmod(rs[k]->beat_t[i] + 250, 500.0) - 250; n++; }
        mean[k] = n ? acc / n : 1e9;
        EXPECT(n > 20 && !rs[k]->bad, "timing %+d: %d beats, %d bad outputs", leads[k], n, rs[k]->bad);
    }
    EXPECT(fabs((mean[0] - mean[1]) - 100) < 15, "+100 ms moved the beats %.0f ms earlier", mean[0] - mean[1]);
    EXPECT(fabs((mean[2] - mean[0]) - 60) < 15, "-60 ms moved the beats %.0f ms later", mean[2] - mean[0]);
    /* intensity: subtle changes colour less than balanced, lively at least as much */
    int changes[3];
    for (int i = AUTO_SUBTLE; i <= AUTO_LIVELY; i++) {
        static Run r; setup(&a); auto_set_intensity(&a, i);
        AutoPalette p = { 3, { 1, 28, 44 }, { 500, 300, 200 }, 0 }; auto_set_palette(&a, &p, -1);
        srand(9); memset(&r, 0, sizeof r); run(&a, 124, 24, 0.5, &r);
        changes[i] = r.idx_changes;
        EXPECT(!r.bad, "intensity %d: %d bad outputs", i, r.bad);
    }
    EXPECT(changes[AUTO_SUBTLE] < changes[AUTO_BALANCED] && changes[AUTO_BALANCED] <= changes[AUTO_LIVELY],
           "colour changes subtle %d, balanced %d, lively %d", changes[0], changes[1], changes[2]);
    /* Expressive: a new colour every other beat in a groove, where Balanced has one a bar */
    EXPECT(changes[AUTO_LIVELY] >= 1.6 * changes[AUTO_BALANCED], "lively %d colour changes, balanced %d: not ~2x",
           changes[AUTO_LIVELY], changes[AUTO_BALANCED]);
    /* a change mid-song (calmer while driving): the beat carries on */
    static Run m1, m2; setup(&a);
    srand(11); memset(&m1, 0, sizeof m1); run(&a, 124, 10, 0.5, &m1);
    double bpm = auto_bpm(&a);
    auto_set_intensity(&a, AUTO_SUBTLE); auto_set_lead(&a, 80);
    memset(&m2, 0, sizeof m2); run(&a, 124, 6, 0.5, &m2);
    EXPECT(bpm > 120 && fabs(auto_bpm(&a) - bpm) < 2 && m2.beats >= 10 && !m2.bad,
           "after a mid-song change: %.1f BPM (was %.1f), %d beats", auto_bpm(&a), bpm, m2.beats);
}

/* Brightness changes (swing): each step swings further than the one before, Steady and the others stay in range, and
   the step outlasts a new song */
static void test_swing(void) {
    static Auto a; static Run r[4];
    setup(&a);
    auto_set_swing(&a, 9);  EXPECT(a.swing == AUTO_LARGE, "swing 9 -> %d", a.swing);
    auto_set_swing(&a, -1); EXPECT(a.swing == AUTO_STEADY, "swing -1 -> %d", a.swing);
    double range[4];
    for (int k = AUTO_SMALL; k <= AUTO_LARGE; k++) {
        setup(&a); auto_set_swing(&a, k);
        srand(21); memset(&r[k], 0, sizeof(Run)); run(&a, 124, 20, 0.5, &r[k]);
        range[k] = r[k].late_max - r[k].late_min;
        EXPECT(!r[k].bad && r[k].beats > 30, "swing %d: %d bad outputs, %d beats", k, r[k].bad, r[k].beats);
    }
    EXPECT(range[AUTO_SMALL] < range[AUTO_MEDIUM] && range[AUTO_MEDIUM] < range[AUTO_LARGE],
           "swing ranges small %.2f, medium %.2f, large %.2f", range[1], range[2], range[3]);
    EXPECT(r[AUTO_LARGE].late_min < r[AUTO_SMALL].late_min - 0.15, "large rests at %.2f, small at %.2f",
           r[AUTO_LARGE].late_min, r[AUTO_SMALL].late_min);
    static Run q; setup(&a); auto_set_swing(&a, AUTO_LARGE);
    srand(3); memset(&q, 0, sizeof q); run(&a, 124, 6, 0.5, &q); run(&a, 124, 2, 0, &q); run(&a, 124, 4, 0.5, &q);
    EXPECT(a.swing == AUTO_LARGE, "a new song reset the swing to %d", a.swing);
}

/* the voice: sung notes (a pitch with vibrato, glides between notes) against what shares its range but holds its pitch
   (a guitar or synth chord) and what has none (noise, drums). Each kind runs `secs` over a steady kick; returns the
   average of auto_voice over the last 2 s, and the ms from `switch_at` until it's past 0.5 (-1: never) */
enum { V_SUNG, V_HELD, V_NOISE, V_HELD_THEN_SUNG };
static double run_voice(Auto *a, int kind, double secs, double amp, double switch_at, int *open_ms) {
    static float ring[NFFT], re[NFFT], im[NFFT];
    memset(ring, 0, sizeof ring);
    double ph[16] = {0}, cph[3][16] = {{0}}, acc = 0; int nacc = 0, bad = 0; long long s = 0, total = (long long)(secs * RATE);
    *open_ms = -1;
    const double notes[4] = { 220, 247, 262, 196 }, chord[3] = { 110, 165, 220 };
    while (s + HOP <= total) {
        memmove(ring, ring + HOP, sizeof(float) * (NFFT - HOP));
        double e = 0;
        for (int i = 0; i < HOP; i++) {
            double t = (double)(s + i) / RATE, x = 0, bp = fmod(t, 0.5);
            x += 0.5 * amp * sin(2 * M_PI * (50 + 80 * exp(-bp * 30)) * bp) * exp(-bp * 9);   /* a kick at 120 BPM */
            int sung = kind == V_SUNG || (kind == V_HELD_THEN_SUNG && t >= switch_at);
            if (sung) {   /* a note every 0.8 s, gliding over 60 ms into the next, 5.5 Hz vibrato of +-40 cents */
                int k = (int)(t / 0.8); double into = fmod(t, 0.8);
                double f = notes[k % 4], prev = notes[(k + 3) % 4];
                if (into < 0.06) f = prev * pow(f / prev, into / 0.06);
                f *= pow(2, 40 / 1200.0 * sin(2 * M_PI * 5.5 * t));
                for (int h = 1; h <= 16; h++) { ph[h - 1] += 2 * M_PI * h * f / RATE; x += amp * 0.6 / h * sin(ph[h - 1]); }
            } else if (kind == V_HELD || kind == V_HELD_THEN_SUNG) {   /* a chord held, as a guitar or a pad */
                for (int c = 0; c < 3; c++)
                    for (int h = 1; h <= 16; h++) { cph[c][h - 1] += 2 * M_PI * h * chord[c] / RATE; x += amp * 0.3 / h * sin(cph[c][h - 1]); }
            } else {   /* noise: hats and cymbals, no pitch */
                x += amp * 0.4 * ((rand() / (double)RAND_MAX) * 2 - 1);
            }
            ring[NFFT - HOP + i] = (float)x; e += x * x;
        }
        double db = 10 * log10(e / HOP + 1e-20);
        for (int i = 0; i < NFFT; i++) { re[i] = ring[i] * win[i]; im[i] = 0; }
        fft(re, im);
        AutoOut o = auto_frame(a, re, im, db);
        if (!(o.level == o.level && o.level >= 0 && o.level <= 1)) bad++;
        double t = (double)s / RATE, v = auto_voice(a);
        if (t >= secs - 2) { acc += v; nacc++; }
        if (switch_at > 0 && t >= switch_at && *open_ms < 0 && v > 0.5) *open_ms = (int)((t - switch_at) * 1000);
        s += HOP;
    }
    EXPECT(!bad, "voice kind %d: %d bad outputs", kind, bad);
    return nacc ? acc / nacc : 0;
}

static void test_voice(void) {
    static Auto a; int open;
    setup(&a); srand(3); double sung = run_voice(&a, V_SUNG, 6, 0.3, 0, &open);
    setup(&a); srand(3); double held = run_voice(&a, V_HELD, 6, 0.3, 0, &open);
    setup(&a); srand(3); double noise = run_voice(&a, V_NOISE, 6, 0.3, 0, &open);
    setup(&a); srand(3); double quiet = run_voice(&a, V_SUNG, 6, 0.03, 0, &open);
    EXPECT(sung > 0.8, "a sung line: voice %.2f (want > 0.8)", sung);
    EXPECT(held < 0.1, "a held chord (guitar, pad): voice %.2f (want < 0.1)", held);
    EXPECT(noise < 0.1, "noise (hats, cymbals): voice %.2f (want < 0.1)", noise);
    EXPECT(fabs(quiet - sung) < 0.1, "20 dB quieter: voice %.2f against %.2f", quiet, sung);
    /* a voice coming in over a held chord: the light hears it within a third of a second */
    setup(&a); srand(3); double after = run_voice(&a, V_HELD_THEN_SUNG, 8, 0.3, 4, &open);
    EXPECT(after > 0.8 && open >= 0 && open < 330, "a voice over a chord: %.2f, half sure after %d ms (want < 330)", after, open);
    if (getenv("AP_TEST_VERBOSE")) printf("voice: sung %.2f, held %.2f, noise %.2f, quiet %.2f, over a chord %.2f after %d ms\n", sung, held, noise, quiet, after, open);
}

/* a followed beat kept through a dip in steadiness (a new part's first seconds, a hi-hat break: Cherry Waves 1:26) while
   the clicks go on: steadiness is forced to 0 from `dip_at`. Returns the share of the seconds `from`..`to` with the beat
   followed, and the beats acted on in them */
static double run_dip(Auto *a, double secs, double dip_at, double from, double to, int *beats) {
    static float ring[NFFT], re[NFFT], im[NFFT];
    memset(ring, 0, sizeof ring);
    long long s = 0, total = (long long)(secs * RATE); int on = 0, all = 0; *beats = 0;
    double sp = 60.0 / 124;
    while (s + HOP <= total) {
        memmove(ring, ring + HOP, sizeof(float) * (NFFT - HOP));
        double e = 0;
        for (int i = 0; i < HOP; i++) {
            double t = (double)(s + i) / RATE, ph = fmod(t, sp), h = fmod(t + sp / 2, sp);
            double x = 0.5 * sin(2 * M_PI * (50 + 80 * exp(-ph * 30)) * ph) * exp(-ph * 9) + 0.08 * ((rand() / (double)RAND_MAX) * 2 - 1) * exp(-h * 80);
            ring[NFFT - HOP + i] = (float)x; e += x * x;
        }
        for (int i = 0; i < NFFT; i++) { re[i] = ring[i] * win[i]; im[i] = 0; }
        fft(re, im);
        double t = (double)s / RATE;
        if (t >= dip_at) a->tconf = 0;
        AutoOut o = auto_frame(a, re, im, 10 * log10(e / HOP + 1e-20));
        if (t >= dip_at) a->tconf = 0;
        if (t >= from && t < to) { all++; on += a->beat_on; *beats += o.beat; }
        s += HOP;
    }
    return all ? (double)on / all : 0;
}

static void test_beat_hold(void) {
    static Auto a; int beats;
    /* 12 s of beat, then 8 s where its steadiness reads 0: the beat is kept, and the light stays on it */
    setup(&a); srand(13); double kept = run_dip(&a, 20, 12, 12, 20, &beats);
    EXPECT(kept > 0.99 && beats >= 14, "a beat through 8 s of dip: followed %.0f%% of it, %d beats (want all of it, 14+)", 100 * kept, beats);
    EXPECT(a.held, "the beat isn't marked as kept through the dip");
    /* ... but not for ever: after BEAT_HOLD_MS of dip it has to be steady again */
    setup(&a); srand(13); double late = run_dip(&a, 12 + BEAT_HOLD_MS / 1000.0 + 6, 12, 12 + BEAT_HOLD_MS / 1000.0 + 3, 12 + BEAT_HOLD_MS / 1000.0 + 6, &beats);
    EXPECT(late < 0.01, "still following %.0f%% of the time %d s into a dip (want none after %d s)", 100 * late, BEAT_HOLD_MS / 1000 + 3, BEAT_HOLD_MS / 1000);
    /* a beat not yet followed isn't taken up in a dip */
    setup(&a); srand(13); double fresh_dip = run_dip(&a, 10, 0, 0, 10, &beats);
    EXPECT(fresh_dip < 0.01, "a beat with no steadiness from the start was followed %.0f%% of the time", 100 * fresh_dip);
}

int main(void) {
    for (int i = 0; i < NFFT; i++) { float h = sinf((float)M_PI * i / (NFFT - 1)); win[i] = h * h; }   /* Hann */
    srand(1);
    test_tempo();
    test_silence();
    test_next_song();
    test_colours();
    test_determinism();
    test_style();
    test_swing();
    test_voice();
    test_beat_hold();
    printf("auto engine tests: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
