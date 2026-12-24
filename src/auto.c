/* auto — the Auto lighting mode. See auto.h for what it does. */
#include "auto.h"
#include "artpal.h"
#include <math.h>
#include <string.h>

#define H(i) ((int)((i) & (AUTO_HIST - 1)))
#define TIGHT 5.0               /* BTrack's tightness of the beat-to-beat window */
#define ALPHA 0.9               /* weight of the past in the cumulative beat score */
#define BASS_ON 3.0             /* bass onset activity that counts as drums (a kick every beat: ~5-10; leakage: < 1) */
#define CHECK 6                 /* frames either side of a predicted beat an onset may fall (~64 ms) */
#ifndef TEMPO_START
#define TEMPO_START 140         /* frames of sound before the first tempo estimate (~1.5 s) */
#endif
#ifndef TRUST_T0
#define TRUST_T0 0.2            /* the beat is followed only over this steadiness (RAYE's 0:20-0:33 has none, at 0.33) */
#endif
#ifndef CALM_LOUD
#define CALM_LOUD 0.35          /* a loud part without drums: onset pulses up to groove size (RAYE 0:31, "not reactive") */
#endif
#ifndef NEW_SONG_MS
#define NEW_SONG_MS 1000        /* silence that starts a new song (its tempo, beats, scale and history) */
#endif
#ifndef BAR_DECAY
#define BAR_DECAY 0.92          /* the bar-start evidence fades this much a beat (~12 beats): a slip is put right in a few bars */
#endif
#ifndef RECHECK
#define RECHECK 300             /* frames of sound (~3.2 s) when the first tempo is listened to again with a full window */
#endif
#ifndef HOLD_TCONF
#define HOLD_TCONF 0.4          /* the tempo followed is held against a rival only if at least this steady */
#endif
#ifndef KICK_W
#define KICK_W 1.5              /* extra weight of bass onsets in the beat tracker: the light keeps time with the kick, the
                                   beat people feel (Woman: hats and claps between the kicks took the beat for 26 s) */
#endif
#ifndef BEAT_HOLD_MS
#define BEAT_HOLD_MS 20000      /* a beat already followed is kept this long through a dip in steadiness (a new part's first
                                   seconds, a hi-hat break): Cherry Waves 1:26 (6 s), Never Forget You 2:16-2:34 (18 s) */
#endif
#ifndef VOICE_MATCH
#define VOICE_MATCH 0.4         /* how well the voice range's harmonic pattern must line up with a frame before's to count */
#endif
#ifndef VOICE_FLAT
#define VOICE_FLAT 10           /* the spectrum's outline: the average over this many 20-cent steps either side (420 cents) */
#endif
#ifndef VOICE_G0
#define VOICE_G0 0.08           /* pitch moving this much of the time (held over ~0.6 s): no voice ... */
#endif
#ifndef VOICE_G1
#define VOICE_G1 0.25           /* ... this much: a voice for sure */
#endif

/* what each intensity does: colour every N bars when calm, every N beats in a groove (4: on the bar), every N beats at a
   peak (a whole bar when that would be quicker than min_ms), how big the accents are, whether a calm colour change dips
   first, how much the voice moves the light, how big a pulse an onset gives when there's no steady beat to follow, and
   how quickly a pulse fades (x the usual: below 1 the light dips further between beats, above 1 it glides), and how low
   it rests between beats in a groove or a peak (x the usual), and in calm parts (x the usual), and the least time
   between any two colour changes, a new section's included (it waits for a beat after that, unless `now`), how long a
   new level of the music has to hold before the light takes it up (x the usual), and whether a new part's colour comes
   at once rather than on the next beat */
typedef struct { int calm_bars, groove_beats, peak_beats; double breath, groove_down, groove_beat, peak, section, loose; int dip;
                 double min_ms, voice, onset, decay, floor, calm_floor, settle_ms, hold; int now; } Style;
static const Style STYLE[4] = {
    /* subtle   */ { 4, 8, 4, 0.25, 0.40, 0.20, 0.55, 0.60, 0.50, 1, 3000, 0.25, 0.35, 1.00, 1.00, 1.00,  250, 0.90, 0 },
    /* balanced */ { 2, 4, 2, 0.35, 0.75, 0.50, 1.00, 1.00, 1.00, 1, 1000, 0.40, 0.70, 1.00, 1.00, 1.00,  250, 0.80, 0 },
    /* lively   */ { 2, 2, 1, 0.60, 1.00, 0.90, 1.00, 1.00, 1.00, 0,  330, 0.60, 1.00, 0.90, 0.40, 0.70,  200, 0.50, 1 },   /* "Expressive" in the app:
                      the deepest swing, from near the bottom of the range between beats to the top on each one; a new
                      colour every other beat in a groove and on every beat at a peak, a new part's at once */
    /* driving  */ { 2, 8, 2, 0.30, 0.60, 0.40, 0.80, 0.90, 0.75, 1, 1500, 0.30, 0.55, 1.25, 1.00, 1.00, 1500, 1.00, 0 },   /* out of Park: on the beat,
                      medium pulses that glide, a new colour every other bar at most and never within 1.5 s */
};
#define TALK_GAP_DB 18
#define SWAP_MS 110             /* a calm colour change: dim, swap at the bottom this long after (or 0.18 of a beat), brighten */          /* a word gap: this far under the loudest of the last ~2 s */

static double kf(double hop, double tau_ms) { return 1.0 - exp(-hop / tau_ms); }
static double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
/* Power of FFT bin k. */
static double bin_power(const float *re, const float *im, int k) { double x = re[k], y = im[k]; return x * x + y * y; }


static double de(const Auto *a, int i, int j) {
    double dl = a->wlab[i][0] - a->wlab[j][0], da = a->wlab[i][1] - a->wlab[j][1], db = a->wlab[i][2] - a->wlab[j][2];
    return sqrt(dl * dl + da * da + db * db);
}

/* what listening starts from, at first and for each new song */
static void fresh(Auto *a) {
    for (int i = 0; i < AUTO_NT; i++) a->tp[i] = 1.0 / AUTO_NT;
    a->last_onset = -1000;
    a->loud_since = -1;
    a->odf_from = -1;
    a->nov_ref = 2;
    a->down_pos = 0;
    a->bar_pos = 3;            /* the first beat acted on is position 0 */
    a->tier = AUTO_SILENT;
    a->talk_since = a->music_since = -1;
    for (int i = 0; i < AUTO_VG; i++) {   /* the pitch grid: 500 Hz up in 20-cent steps, each between two bins */
        double fl = 500 * pow(2, i * 20 / 1200.0) / (a->bin_hz > 0 ? a->bin_hz : 23.4375);
        int k = (int)floor(fl);
        if (k > a->nfft / 2 - 2) k = a->nfft / 2 - 2;
        a->vg_k[i] = (short)k; a->vg_f[i] = (float)(fl - k);
    }
}

/* a new song: everything heard so far is forgotten (tempo, beats, onsets, loudness scale, the song's history, voice,
   sections); the setup, the cover's colours and where the colour cycle is are kept. Called in a silence. */
static void new_song(Auto *a) {
    double hop_ms = a->hop_ms, silence_db = a->silence_db, bin_hz = a->bin_hz;
    int nfft = a->nfft, lead = a->lead, intensity = a->intensity, swing = a->swing, ncyc = a->ncyc, cpos = a->cpos, scene = a->scene, idx = a->idx;
    int lo_bin[AUTO_NB], hi_bin[AUTO_NB], cyc[AUTO_SEQ];
    memcpy(lo_bin, a->lo_bin, sizeof lo_bin); memcpy(hi_bin, a->hi_bin, sizeof hi_bin); memcpy(cyc, a->cyc, sizeof cyc);
    const unsigned char *wr = a->wr, *wg = a->wg, *wb = a->wb;
    float wlab[64][3]; unsigned char pale[64];
    memcpy(wlab, a->wlab, sizeof wlab); memcpy(pale, a->pale, sizeof pale);
    AutoPalette pal = a->pal;
    long long n = a->n, quiet_since = a->quiet_since, last_change = a->last_change;

    memset(a, 0, sizeof *a);
    a->hop_ms = hop_ms; a->silence_db = silence_db; a->bin_hz = bin_hz; a->nfft = nfft; a->lead = lead; a->intensity = intensity; a->swing = swing;
    memcpy(a->lo_bin, lo_bin, sizeof lo_bin); memcpy(a->hi_bin, hi_bin, sizeof hi_bin);
    a->wr = wr; a->wg = wg; a->wb = wb;
    memcpy(a->wlab, wlab, sizeof wlab); memcpy(a->pale, pale, sizeof pale);
    a->pal = pal; memcpy(a->cyc, cyc, sizeof cyc); a->ncyc = ncyc; a->cpos = cpos; a->scene = scene; a->idx = idx;
    a->n = n; a->quiet_since = quiet_since; a->last_change = last_change;
    a->gap_done = 1;           /* this silence has started the song: it doesn't start another */
    fresh(a);
}

void auto_init(Auto *a, double hop_ms, int nfft, int rate, int lead_ms, int silence_db,
               const unsigned char *wr, const unsigned char *wg, const unsigned char *wb, const unsigned char *pale) {
    memset(a, 0, sizeof *a);
    a->hop_ms = hop_ms > 1 ? hop_ms : 10.667;
    a->nfft = nfft;
    auto_set_lead(a, lead_ms);
    a->intensity = AUTO_BALANCED;
    a->swing = AUTO_MEDIUM;
    a->silence_db = silence_db;
    double bin = (double)rate / nfft;
    a->bin_hz = bin;
    int prev = 0;
    for (int b = 0; b < AUTO_NB; b++) {   /* log-spaced, each band at least one bin of its own */
        double f0 = 30 * pow(16000.0 / 30, (double)b / AUTO_NB), f1 = 30 * pow(16000.0 / 30, (double)(b + 1) / AUTO_NB);
        int lo = (int)ceil(f0 / bin), hi = (int)floor(f1 / bin);
        if (lo <= prev) lo = prev + 1;
        if (hi < lo) hi = lo;
        if (hi > nfft / 2 - 1) hi = nfft / 2 - 1;
        if (lo > hi) lo = hi;
        a->lo_bin[b] = lo; a->hi_bin[b] = hi; prev = hi;
    }
    a->wr = wr; a->wg = wg; a->wb = wb;
    for (int i = 0; i < 64; i++) {
        art_oklab(wr[i], wg[i], wb[i], a->wlab[i]);
        a->pale[i] = pale ? pale[i] : 0;
    }
    a->quiet_since = -1;
    fresh(a);
}

void auto_set_lead(Auto *a, int lead_ms) {
    if (lead_ms < AUTO_LEAD_MIN) lead_ms = AUTO_LEAD_MIN;
    if (lead_ms > AUTO_LEAD_MAX) lead_ms = AUTO_LEAD_MAX;
    a->lead = (int)lround(lead_ms / a->hop_ms);
}

void auto_set_intensity(Auto *a, int intensity) {
    a->intensity = intensity < AUTO_SUBTLE ? AUTO_SUBTLE : intensity > AUTO_DRIVING ? AUTO_DRIVING : intensity;
}

void auto_set_swing(Auto *a, int swing) {
    a->swing = swing < AUTO_STEADY ? AUTO_STEADY : swing > AUTO_LARGE ? AUTO_LARGE : swing;
}

/* ---------- colours ---------- */

/* the wheel colour nearest `from` turned by deg degrees of hue (in OKLab), with at least chroma cmin */
static int turned(const Auto *a, int from, double deg, double cmin) {
    float t[3] = { a->wlab[from][0], a->wlab[from][1], a->wlab[from][2] };
    double C = sqrt(t[1] * t[1] + t[2] * t[2]), h = C > 1e-4 ? atan2(t[2], t[1]) : 4.0;   /* a grey: from blue */
    if (C < cmin) C = cmin;
    h += deg * M_PI / 180;
    t[1] = (float)(C * cos(h)); t[2] = (float)(C * sin(h));
    if (t[0] < 0.55f) t[0] = 0.55f;
    return art_nearest_lab(t, a->wr, a->wg, a->wb, a->pale, 1);
}

static void build_cycle(Auto *a) {
    int n = a->pal.n;
    if (n <= 0) { a->ncyc = 0; return; }
    double w[AUTO_MAXPAL], tot = 0;
    for (int i = 0; i < n; i++) { w[i] = a->pal.share_pm[i] > 0 ? a->pal.share_pm[i] : 1000.0 / n; tot += w[i]; }
    /* flatter than the cover: the main colour leads without coming back every other change (a cover with two colours
       went A-B-A-B for a whole song) */
    for (int i = 0; i < n; i++) w[i] = sqrt(w[i] / tot);
    tot = 0; for (int i = 0; i < n; i++) tot += w[i];
    for (int i = 0; i < n; i++) { w[i] /= tot; if (w[i] < 0.12) w[i] = 0.12; if (n >= 4 && w[i] > 0.34) w[i] = 0.34; }
    int home = a->scene % (n < 3 ? n : 3);              /* each section puts another of the main colours first */
    if (home) { double x = w[0]; w[0] = w[home]; w[home] = x; }
    int cnt[AUTO_MAXPAL] = {0}, last = -1;
    for (int k = 0; k < AUTO_SEQ; k++) {                 /* weighted round robin, never the same twice running */
        int best = -1; double bv = -1e9;
        for (int i = 0; i < n; i++) {
            if (i == last && n > 1) continue;
            double v = w[i] * (k + 1) - cnt[i];
            if (v > bv) { bv = v; best = i; }
        }
        a->cyc[k] = best; cnt[best]++; last = best;
    }
    a->ncyc = AUTO_SEQ; a->cpos = 0;
}
static int home_colour(const Auto *a) { return a->ncyc ? a->pal.idx[a->cyc[0]] : a->idx; }
static int next_colour(Auto *a) {
    if (!a->ncyc) return a->idx;
    for (int k = 0; k < AUTO_SEQ; k++) {
        a->cpos = (a->cpos + 1) % a->ncyc;
        int c = a->pal.idx[a->cyc[a->cpos]];
        if (c != a->idx || a->pal.n == 1) return c;
    }
    return a->idx;
}
static int contrast_colour(Auto *a) {     /* the palette colour that looks most unlike the one showing */
    int best = a->idx; double bd = -1;
    for (int i = 0; i < a->pal.n; i++) {
        double d = de(a, a->pal.idx[i], a->idx);
        if (d > bd) { bd = d; best = a->pal.idx[i]; }
    }
    for (int k = 0; k < a->ncyc; k++) if (a->pal.idx[a->cyc[k]] == best) { a->cpos = k; break; }
    return best;
}

void auto_set_palette(Auto *a, const AutoPalette *p, int own) {
    AutoPalette q; memset(&q, 0, sizeof q);
    if (p && p->n > 0) {
        q.n = p->n > AUTO_MAXPAL ? AUTO_MAXPAL : p->n;
        for (int i = 0; i < q.n; i++) { q.idx[i] = p->idx[i] & 63; q.share_pm[i] = p->share_pm[i]; }
        for (int i = 1; i < q.n; i++)     /* biggest share first: "the main colour" is the one covering most */
            for (int j = i; j > 0 && q.share_pm[j] > q.share_pm[j - 1]; j--) {
                int t = q.idx[j]; q.idx[j] = q.idx[j - 1]; q.idx[j - 1] = t;
                t = q.share_pm[j]; q.share_pm[j] = q.share_pm[j - 1]; q.share_pm[j - 1] = t;
            }
    }
    int pale = 0;                        /* a white among them (a black-and-white cover, or the owner's white): nothing added
                                            here. What goes with a white can't be told from its hue; for a cover, artpal.c
                                            has seen the picture and has added it already */
    for (int i = 0; i < q.n; i++) if (a->pale[q.idx[i]]) pale = 1;
    if (q.n == 0 && own >= 0 && own < 64 && a->pale[own]) { q.n = 1; q.idx[0] = own; q.share_pm[0] = 1000; pale = 1; }
    q.given = p && p->given > 0 && p->given <= q.n ? p->given : q.n ? q.n : 1;
    if (q.n >= 2 && q.n < 4 && a->wr && !pale) {   /* two or three colours: neighbours of the cover's own, so a song has 4 or more */
        static const double turns[] = { 30, -30, 55, -55 };
        int have = q.n;
        for (int k = 0; k < 4 * have && q.n < 4; k++) {
            int from = q.idx[k % have], c = turned(a, from, turns[k / have], 0.10), dup = 0;
            for (int j = 0; j < q.n; j++) if (de(a, c, q.idx[j]) < 0.08) dup = 1;
            if (!dup) { q.idx[q.n] = c; q.share_pm[q.n] = q.share_pm[have - 1] / 2 + 1; q.n++; }
        }
    }
    if (q.n <= 1 && a->wr && !pale) {   /* one colour or none: companions that suit it */
        int from_cover = q.n == 1, home = from_cover ? q.idx[0] : (own >= 0 && own < 64 ? own : 0);
        static const double cover_turns[] = { 35, -35 }, own_turns[] = { 40, -40, 180 };
        const double *t = from_cover ? cover_turns : own_turns;
        int nt = from_cover ? 2 : 3;
        q.n = 1; q.idx[0] = home; q.share_pm[0] = from_cover ? 600 : 450;
        for (int i = 0; i < nt && q.n < AUTO_MAXPAL; i++) {
            int c = turned(a, home, t[i], 0.12), dup = 0;
            for (int j = 0; j < q.n; j++) if (de(a, c, q.idx[j]) < 0.05) dup = 1;
            if (!dup) { q.idx[q.n] = c; q.share_pm[q.n] = from_cover ? 200 : 180; q.n++; }
        }
    }
    int same = q.n == a->pal.n && q.given == a->pal.given;
    for (int i = 0; same && i < q.n; i++) same = q.idx[i] == a->pal.idx[i] && q.share_pm[i] == a->pal.share_pm[i];
    if (same && a->ncyc) return;
    int first = a->pal.n == 0;
    a->pal = q;
    build_cycle(a);
    if (first) a->idx = home_colour(a);   /* a new cover: its colours come in on the next change */
}

/* ---------- tempo ---------- */

static double acf_at(const double *acf, int max, double lag) {
    int i = (int)lag; double f = lag - i;
    if (i < 0 || i + 1 > max) return 0;
    return acf[i] * (1 - f) + acf[i + 1] * f;
}

static void tempo_update(Auto *a) {
    long long have = a->odf_from >= 0 ? a->n - a->odf_from + 1 : 0;   /* this song's onsets only */
    int W = have < AUTO_ACW ? (int)have : AUTO_ACW;
    if (W < 128) return;
    float x[AUTO_ACW]; double mean = 0;
    for (int i = 0; i < W; i++) { x[i] = a->odf[H(a->n - W + 1 + i)]; mean += x[i]; }
    mean /= W;
    double var = 0;
    for (int i = 0; i < W; i++) { x[i] -= (float)mean; var += (double)x[i] * x[i]; }
    if (var < 1e-6) return;
    int maxlag = (int)(4 * 60000.0 / (AUTO_BPM_LO * a->hop_ms)) + 2;
    if (maxlag > W - 64) maxlag = W - 64;
    double acf[AUTO_ACW];
    for (int L = 0; L <= maxlag; L++) {
        double s = 0;
        for (int i = 0; i + L < W; i++) s += (double)x[i] * x[i + L];
        acf[L] = s / (W - L);
    }
    if (acf[0] <= 0) return;
    double obs[AUTO_NT], mo = 0;
    for (int k = 0; k < AUTO_NT; k++) {
        double bpm = AUTO_BPM_LO + k, lag = 60000.0 / (bpm * a->hop_ms), comb = 0;
        for (int m = 1; m <= 4; m++) if (m * lag < maxlag) comb += acf_at(acf, maxlag, m * lag) / m;
        double z = log2(bpm / 115.0) / 0.9;
        obs[k] = comb > 0 ? comb / acf[0] * exp(-0.5 * z * z) : 0;
        if (obs[k] > mo) mo = obs[k];
    }
    if (mo <= 0) return;
    double nt[AUTO_NT], tot = 0;
    for (int k = 0; k < AUTO_NT; k++) {     /* the tempo moves slowly: a Gaussian step of ~2.5 BPM */
        double p = 0;
        for (int j = k - 8; j <= k + 8; j++) if (j >= 0 && j < AUTO_NT) p += a->tp[j] * exp(-0.5 * (j - k) * (j - k) / 6.25);
        nt[k] = p * (0.05 + obs[k] / mo);
        tot += nt[k];
    }
    if (tot <= 0) return;
    int best = 0;
    for (int k = 0; k < AUTO_NT; k++) { a->tp[k] = nt[k] / tot; if (a->tp[k] > a->tp[best]) best = k; }
    /* hold the tempo being followed while another only flickers ahead of it: a different tempo has to lead clearly (1.5x)
       for ~2 s before the beat follows it (RAYE's build swapped between 110 and 145 BPM several times a second). Not in
       the first seconds, nor when the tempo held has no steady pulse behind it (talk, a free intro): there's nothing
       worth keeping yet. */
    if (a->period > 0 && a->tconf >= HOLD_TCONF && a->sound_frames * a->hop_ms > 6000) {   /* only a tempo worth keeping */
        double cur = 60000.0 / (a->period * a->hop_ms) - AUTO_BPM_LO;
        int lo = (int)floor(cur * 0.96 - AUTO_BPM_LO * 0.04), hi = (int)ceil(cur * 1.04 + AUTO_BPM_LO * 0.04), local = -1;
        if (lo < 0) lo = 0;
        if (hi > AUTO_NT - 1) hi = AUTO_NT - 1;
        for (int k = lo; k <= hi; k++) if (local < 0 || a->tp[k] > a->tp[local]) local = k;
        if (local >= 0 && local != best && (best < lo || best > hi)) {
            if (a->tp[best] > 1.5 * a->tp[local]) a->tvotes++; else a->tvotes = 0;
            if (a->tvotes < 6) best = local; else a->tvotes = 0;
        } else a->tvotes = 0;
    }
    double fb = best;
    if (best > 0 && best < AUTO_NT - 1) {   /* between the whole BPMs */
        double l = a->tp[best - 1], c = a->tp[best], r = a->tp[best + 1], d = l - 2 * c + r;
        if (d < 0) { double off = 0.5 * (l - r) / d; fb += off < -0.5 ? -0.5 : off > 0.5 ? 0.5 : off; }
    }
    double bpm = AUTO_BPM_LO + fb, lag = 60000.0 / (bpm * a->hop_ms);
    double c = acf_at(acf, maxlag, lag) / acf[0];
    a->tconf += 0.3 * (clamp01(c * 2) - a->tconf);
    if (a->period <= 0) a->m0 = 1;          /* first tempo: predict a beat right away */
    a->period = lag;
}

/* ---------- beats (after BTrack) ---------- */

static void make_window(Auto *a) {
    double P = a->period;
    int v0 = (int)lround(P / 2), v1 = (int)lround(2 * P);
    a->wlen = v1 - v0 + 1;
    if (a->wlen > (int)(sizeof a->wtab / sizeof a->wtab[0])) a->wlen = sizeof a->wtab / sizeof a->wtab[0];
    for (int j = 0; j < a->wlen; j++) {
        double v = v0 + j, z = TIGHT * log(v / P);
        a->wtab[j] = (float)exp(-0.5 * z * z);
    }
    a->wper = P;
}

static void predict(Auto *a) {
    double P = a->period;
    int Pi = (int)lround(P), v0 = (int)lround(P / 2);
    if (Pi < 4 || Pi > 300) return;
    float fut[301];
    int best = 1; double bv = -1;
    for (int j = 1; j <= Pi; j++) {          /* the beat score carried forward, with no onsets yet */
        double m = 0;
        for (int w = 0; w < a->wlen; w++) {
            long long k = a->n + j - (v0 + w);
            double v = k > a->n ? fut[k - a->n] : (k >= 0 && a->n - k < AUTO_HIST ? a->cs[H(k)] : 0);
            v *= a->wtab[w];
            if (v > m) m = v;
        }
        fut[j] = (float)m;
        double g = (j - P / 2) / (P / 2), s = m * exp(-0.5 * g * g);
        if (s > bv) { bv = s; best = j; }
    }
    a->bcount = best;                     /* frames to the predicted beat */
    a->have_beat = 1;
    a->m0 = best + v0;                    /* the next prediction, half a beat after it */
}

static void check_beats(Auto *a) {        /* did the beats we predicted meet an onset? */
    for (int q = 0; q < 4; q++) {
        long long e = a->expect[q];
        if (e <= 0 || a->n < e + CHECK) continue;
        double best = 0, bl = 0;
        for (long long k = e - CHECK; k <= e + CHECK; k++) {
            if (k < 0 || a->n - k >= AUTO_HIST) continue;
            if (a->odf[H(k)] > best) best = a->odf[H(k)];
            if (a->low[H(k)] > bl) bl = a->low[H(k)];
        }
        int hit = best > a->odf_avg + 1.2 * a->odf_dev + 1;
        a->lock += 0.2 * (hit - a->lock);
        /* the bar's pattern: how strong this beat's onset was, kept per position (a kick and a snare get accents, a beat
           with only a hat a small pulse: trap at 150 BPM then looks like its half-time groove) */
        double str = clamp01((best - a->odf_avg) / (4 * a->odf_dev + 1));
        int pos = a->expect_pos[q];
        a->hit[pos] += 0.35 * (str - a->hit[pos]);
        if (e == a->pulse_e && str < 0.15) a->env *= 0.4;   /* the beat the light pulsed for didn't come: cut it short */
        a->miss_run = str < 0.15 ? a->miss_run + 1 : 0;
        if (bl > 0.5 * a->bass_ref && bl > 20) a->lock += 0.4 * (1 - a->lock);   /* a strong kick on the beat: back in time */
        a->bass_str += 0.25 * (bl - a->bass_str);          /* drums: bass onsets landing on the beats */
        if (a->bass_str > a->bass_ref) a->bass_ref = a->bass_str;
        /* bars: the bar's first beat is where the bass is strongest and where the chords change (with kicks on 1 and 3,
           the bass alone can't tell 1 from 3: pop124's bars came out two beats off). The chord cue is added when a beat
           ends (chord_cue). */
        a->bl_avg += 0.1 * (bl - a->bl_avg);
        for (int i = 0; i < 4; i++) a->bar_acc[i] *= BAR_DECAY;
        a->bar_acc[a->expect_pos[q]] += bl / (a->bl_avg + 1);
        a->last_bl = bl; a->last_pos = a->expect_pos[q]; a->checked++;
        int down = a->down_pos;
        for (int i = 0; i < 4; i++) if (a->bar_acc[i] > a->bar_acc[down] * 1.15) down = i;
        a->down_pos = down;
        a->expect[q] = 0;
    }
}

/* the pitch pattern `now` against `then` (both on the grid, from step g0 up), shifted up to maxs steps either way:
   whether it lines up best shifted, and lines up */
static int pitch_moved(const float *now, const float *then, int g0, int maxs) {
    int len0 = AUTO_VG - g0, best_s = 0;
    double best = -2;
    for (int s = -maxs; s <= maxs; s++) {
        int a0 = g0 + (s > 0 ? s : 0), b0 = g0 + (s < 0 ? -s : 0), len = len0 - (s > 0 ? s : -s);
        double ab = 0, aa = 0, bb = 0;
        for (int i = 0; i < len; i++) { double x = now[a0 + i], y = then[b0 + i]; ab += x * y; aa += x * x; bb += y * y; }
        double c = ab / (sqrt(aa * bb) + 1e-9);
        if (c > best) { best = c; best_s = s; }
    }
    return best_s != 0 && best > VOICE_MATCH;
}

/* a beat has ended: how far its sound (the voice bands, averaged over the beat) moved from two beats before's, as the
   chord cue for the bar's first beat */
static void chord_cue(Auto *a) {
    if (a->vcount >= 4) {
        double dot = 0, n1 = 0, n2 = 0, v[AUTO_VB];
        for (int b = 0; b < AUTO_VB; b++) {
            v[b] = sqrt(a->vacc[b] / a->vcount);
            dot += v[b] * a->vprev[1][b]; n1 += v[b] * v[b]; n2 += (double)a->vprev[1][b] * a->vprev[1][b];
            a->vprev[1][b] = a->vprev[0][b]; a->vprev[0][b] = (float)v[b];
        }
        double chg = n1 > 0 && n2 > 0 ? 1 - dot / sqrt(n1 * n2) : 0;
        a->chg_avg += 0.1 * (chg - a->chg_avg);
        a->bar_acc[a->int_pos] += chg / (a->chg_avg + 0.002);
        a->last_chg = chg; a->last_chg_pos = a->int_pos;
    }
    memset(a->vacc, 0, sizeof a->vacc); a->vcount = 0;
    a->int_pos = a->bar_pos;
}

/* ---------- one step ---------- */

AutoOut auto_frame(Auto *a, const float *re, const float *im, double db) {
    AutoOut o; memset(&o, 0, sizeof o);
    const double hop = a->hop_ms, norm = (double)a->nfft * a->nfft;
    const long long n = a->n;
    int silent = db <= a->silence_db;

    /* bands: loudness for the ear, onsets (rise over two frames, 1 dB dead zone), section features. Band levels have a
       floor 35 dB under the music's own loudness: a rise from nothing (leakage, noise) is no onset. */
    double flux = 0, lflux = 0, lw = 0, nov2 = 0, grp[6] = {0};
    double kfast = kf(hop, 600), kslow = kf(hop, 5000);
    double floor_e = a->agc_ready ? pow(10, (a->smooth - 35) / 10) : 1e-11;
    for (int b = 0; b < AUTO_NB; b++) {
        double e = 0;
        for (int k = a->lo_bin[b]; k <= a->hi_bin[b]; k++) e += bin_power(re, im, k);
        e /= norm;
        grp[b / 4] += e;
        if (b >= 9 && b < 9 + AUTO_VB) { a->vring[a->vpos][b - 9] = (float)e; a->vacc[b - 9] += e; }
        double l = 10 * log10(e + floor_e);
        double fc = 30 * pow(16000.0 / 30, (b + 0.5) / AUTO_NB);
        lw += e * (fc < 100 ? 0.4 : fc < 250 ? 0.8 : fc < 6000 ? 1.0 : 0.6);
        if (a->primed >= 2) {
            double d = l - a->lb2[b] - 1.0;
            if (d > 0) { flux += d; if (fc < 120) lflux += d; }   /* kick drum and bass notes */
        }
        a->lb2[b] = a->lb1[b]; a->lb1[b] = l;
    }
    if (!silent) {   /* sections: six broad bands, so a chord change isn't one but drums or a synth coming in are */
        for (int g = 0; g < 6; g++) {
            double l = 10 * log10(grp[g] + floor_e * 4);
            if (!a->agc_ready) a->fast_lb[g] = a->slow_lb[g] = l;
            a->fast_lb[g] += kfast * (l - a->fast_lb[g]);
            a->slow_lb[g] += kslow * (l - a->slow_lb[g]);
            double d = a->fast_lb[g] - a->slow_lb[g]; nov2 += d * d;
        }
    }
    a->vcount++;
    a->vpos = (a->vpos + 1) % AUTO_VMED;
    if (a->vfill < AUTO_VMED) a->vfill++;
    if (a->primed < 2) a->primed++;
    double L = 10 * log10(lw + 1e-12);
    if (silent) flux = lflux = 0;
    flux += KICK_W * lflux;
    a->odf[H(n)] = (float)flux;
    a->low[H(n)] = (float)lflux;
    a->bass_act += kf(hop, 600) * (lflux - a->bass_act);
    if (a->bass_act > a->bass_act_ref) a->bass_act_ref = a->bass_act;
    a->bass_act_ref *= exp(-hop / 60000);

    /* onsets: a local peak well above the running level, at least ~110 ms apart (one frame late) */
    double onset_s = 0;
    if (n >= 2) {
        double x = a->odf[H(n - 1)];
        if (x > a->odf[H(n - 2)] && x >= flux && x > a->odf_avg + 2.2 * a->odf_dev + 2 && n - 1 - a->last_onset >= 10) {
            o.onset = 1; a->last_onset = n - 1;
            onset_s = clamp01((x - a->odf_avg) / (6 * a->odf_dev + 1e-9));
        }
    }
    if (!silent) {
        double k = kf(hop, 2000);
        a->odf_avg += k * (flux - a->odf_avg);
        a->odf_dev += k * (fabs(flux - a->odf_avg) - a->odf_dev);
    }

    /* the cumulative beat score */
    if (a->period > 0) {
        if (fabs(a->period - a->wper) > 0.01) make_window(a);
        int v0 = (int)lround(a->period / 2); double m = 0;
        for (int w = 0; w < a->wlen; w++) {
            long long k = n - (v0 + w);
            if (k < 0) break;
            double v = a->cs[H(k)] * a->wtab[w];
            if (v > m) m = v;
        }
        a->cs[H(n)] = (float)((1 - ALPHA) * flux + ALPHA * m);
    } else a->cs[H(n)] = (float)flux;

    /* silence: after 1 s of it the next song is taken to start (CarPlay plays songs back to back, with only the songs'
       own silence between them): its tempo, beats, loudness scale and history are its own. With the last song's
       state kept, the next one's beat took 6-24 s to find instead of 2-5 (tools: three pairs of the owner's songs, 0.3,
       1.2 and 3 s apart). Not in talk (its pauses) and not between a click track's clicks (0.5 s). After 2.5 s, talk
       is forgotten too. */
    if (silent) { if (a->quiet_since < 0) a->quiet_since = n; }
    else { a->quiet_since = -1; a->gap_done = 0; if (a->odf_from < 0) a->odf_from = n; }
    long long quiet_ms = a->quiet_since >= 0 ? (long long)((n - a->quiet_since) * hop) : 0;
    if (quiet_ms > NEW_SONG_MS && !a->gap_done && !a->talk && a->sound_frames > 0) {
        new_song(a);           /* the rest of this (silent) frame goes on from there */
    }
    if (quiet_ms > 2500 && a->period > 0) {
        for (int i = 0; i < AUTO_NT; i++) a->tp[i] = 1.0 / AUTO_NT;
        a->period = 0; a->lock = 0; a->have_beat = 0; a->tconf = 0; a->tempo_rechecked = 0; a->heard = 0;
        memset(a->expect, 0, sizeof a->expect); memset(a->bar_acc, 0, sizeof a->bar_acc);
        a->talk = 0; a->lfill = 0; a->gaps = 0; a->talk_since = a->music_since = -1;
    }

    /* talk: a podcast or a radio host leaves gaps between words, well under its loudest; music, even a ballad, fills
       them. Measured over the last ~2 s, every 16 frames. */
    a->lring[a->lpos] = (float)L; a->lpos = (a->lpos + 1) % AUTO_LRING;
    if (a->lfill < AUTO_LRING) a->lfill++;
    if (a->lfill == AUTO_LRING && n % 16 == 0) {
        float mx = -1e9f; int low = 0;
        for (int i = 0; i < AUTO_LRING; i++) if (a->lring[i] > mx) mx = a->lring[i];
        for (int i = 0; i < AUTO_LRING; i++) if (a->lring[i] < mx - TALK_GAP_DB) low++;
        a->gaps += 0.1 * ((double)low / AUTO_LRING - a->gaps);   /* over ~2 s more: speech runs on between pauses */
    }

    /* tempo: every 32 frames (~0.34 s) once ~1.5 s of sound are in, or ~3 s of music counting gaps under 1 s (a click
       track is 94% silence between its clicks: counting only the frames with sound, it took 22 s to get a tempo).
       Counting the gaps for everything moved a quiet intro's first tempo and cost sections (pop124 18 dB down). */
    if (!silent || (a->heard > 0 && quiet_ms < 1000)) a->heard++;
    if (!silent && (a->sound_frames >= TEMPO_START || a->heard >= 2 * TEMPO_START) && n % 32 == 0) {
        /* the first estimate comes from a short window: once ~3 s are in, start the tempo state again from what that
           longer window says (a swung 90 BPM looked like 120 from 1.5 s) */
        if (a->sound_frames >= RECHECK && !a->tempo_rechecked) {
            for (int i = 0; i < AUTO_NT; i++) a->tp[i] = 1.0 / AUTO_NT;
            a->tempo_rechecked = 1;
        }
        tempo_update(a);
    }

    /* beats: predicted half a beat ahead, acted on `lead` frames early */
    int beat = 0;
    if (a->period > 0) {
        if (a->m0 > 0 && --a->m0 == 0) predict(a);
        if (a->have_beat) {
            int lim = (int)(a->period / 2) - 2, lead = a->lead;   /* the next prediction comes half a beat after this one */
            if (lead > lim) lead = lim;
            if (lead < -lim) lead = -lim;
            if (a->bcount <= lead) {
                beat = 1; a->have_beat = 0;
                a->bar_pos = (a->bar_pos + 1) & 3;
                chord_cue(a);
                o.downbeat = a->bar_pos == a->down_pos;
                for (int q = 0; q < 4; q++) if (!a->expect[q]) { a->expect[q] = n + a->bcount; a->expect_pos[q] = a->bar_pos; break; }
            }
            a->bcount--;
        }
    }
    check_beats(a);

    /* energy, scaled per song: a ceiling that rises fast and sinks slowly, a floor the other way */
    if (!silent) {
        if (!a->agc_ready) { a->inst = a->smooth = a->sect = a->mid = a->swl = L; a->agc_ready = 1; }
        a->inst += kf(hop, 60) * (L - a->inst);
        a->swl += kf(hop, L > a->swl ? 80 : 400) * (L - a->swl);   /* the swell: a voice or a build is seen within ~0.1 s */
        a->smooth += kf(hop, 350) * (L - a->smooth);
        a->sect += kf(hop, a->sound_frames * hop < 3000 ? 600 : 3000) * (L - a->sect);
        a->mid += kf(hop, 1000) * (L - a->mid);
        a->sound_frames++;
        if (a->sound_frames * hop < 1500) {   /* the first moments set the scale: a song has to grow to look bigger */
            a->ceil = a->smooth + 10; a->flo = a->smooth - 6;
        } else if (a->smooth > a->ceil) a->ceil += kf(hop, 400) * (a->smooth - a->ceil);
        else a->ceil -= 0.08 * hop / 1000;
        if (a->smooth < a->flo) a->flo += kf(hop, 400) * (a->smooth - a->flo);
        else a->flo += 0.15 * hop / 1000;
        if (a->ceil - a->flo < 12) a->flo = a->ceil - 12;
        if (a->loud_since < 0) a->loud_since = n;
    } else a->loud_since = -1;
    a->bass_ref *= exp(-hop / 60000);
    double span = a->ceil - a->flo > 1 ? a->ceil - a->flo : 12;
    a->I = clamp01((a->inst - a->flo) / span);
    a->Is = clamp01((a->smooth - a->flo) / span);
    a->S = clamp01((a->sect - a->flo) / span);

    /* sections: the spectrum moving away from where it's been (or a jump in energy), at most every 6 s */
    if (!silent && a->agc_ready) {
        a->nov_prev = a->nov;
        a->nov = sqrt(nov2 / 6);
        a->nov_ref += kf(hop, 20000) * (a->nov - a->nov_ref);
        if (a->nov > 2.0 && a->nov > 1.6 * a->nov_ref) a->nov_hi++; else a->nov_hi = 0;
        double jump = a->mid - a->sect;                   /* the last second against the last ~3 s */
        int cand = a->nov_hi * hop >= 300 || jump > 5 || jump < -6;   /* a sound that stays changed, or a big jump */
        int fade = a->lh_n >= 10 && a->smooth < a->p50 - 12;   /* an ending or a quiet tail: not a new part */
        if (cand && !fade && a->sound_frames * hop > 8000 && (n - a->last_section) * hop > 4000 && a->loud_since >= 0 && (n - a->loud_since) * hop > 3000) {
            a->section_pending = 1; a->drop = jump > 5 ? 1 : jump < -3 ? -1 : 0; a->last_section = n;
        }
    }

    /* how much is going on. Calm: no beat with drums under it. Groove: a beat with bass hits on it. Peak: that, in one
       of the song's bigger parts. */
    int locked0 = a->period > 0 && a->lock > 0.45;
    if (a->bass_act > fmax(0.3 * a->bass_act_ref, BASS_ON)) a->last_bass = n;
    double bass_gap = (n - a->last_bass) * hop, beat_ms0 = a->period * hop;
    if (!locked0 || bass_gap > fmax(1100, 4.5 * beat_ms0)) a->rhythmic = 0;   /* a kick a bar is still drums */
    else if (a->last_bass == n) a->rhythmic = 1;
    /* talk: 3 s with word gaps and no steady pulse to call it talk; 2 s of a steady pulse, or without gaps, to call it
       music again. Not "no drums": a low voice puts its syllables where kick drums are (a synthetic male voice was
       heard as drums). How regular the onsets are (tconf) is what tells them apart: talk 0.02-0.37 (macOS `say` and the
       synthetic talk), every test song 0.6-1.0 once its tempo is found, the drumless ballad included. The gaps keep
       music without onsets (a pad, an ambient intro) from looking like talk. */
    int talky = a->tconf < 0.35 && a->gaps > 0.10, musicy = a->tconf > 0.5 || a->gaps < 0.05;
    if (!silent) {   /* the gaps between words are often as quiet as silence: they don't break the count */
        if (talky) { if (a->talk_since < 0) a->talk_since = n; } else a->talk_since = -1;
        if (musicy) { if (a->music_since < 0) a->music_since = n; } else a->music_since = -1;
    }
    if (!a->talk && a->talk_since >= 0 && (n - a->talk_since) * hop >= 3000) a->talk = 1;
    else if (a->talk && a->music_since >= 0 && (n - a->music_since) * hop >= 2000) {
        a->talk = 0;
        a->section_pending = 1; a->drop = 1; a->last_section = n;   /* music after talk: a new part */
    }
    /* a real calm part: calm with the beat known and still no drums, or with no bass at all. Not the first moments of a
       song with drums, before the beat is found (every one of the owner's songs got a "new part" at 4 s from that). */
    if (a->tier == AUTO_CALM && !silent && !a->talk && (locked0 || a->bass_act < BASS_ON) && a->sound_frames * hop > 1500) {
        a->calm_real += hop;
        a->calm_at = n;
        /* from the fast loudness: the slow one still remembers the loud part just before */
        if (!a->calm_ready) { a->calm_level = a->smooth; a->calm_ready = 1; }
        a->calm_level += kf(hop, 3000) * (a->smooth - a->calm_level);
    }
    if (a->tier != AUTO_CALM) a->calm_real = 0;
    /* the song so far: its loudness once a second while it has drums. Its usual loudness (median) and what only its
       bigger parts reach (70th percentile) say what a peak is in this song. Real songs are mastered loud from start to
       end: "2.5 dB over the loudness of the first seconds with a beat" called 94-97% of three of the owner's songs
       peaks. */
    if (!silent && !a->talk && a->rhythmic && a->sound_frames * hop > 3000 && n >= a->lh_next) {
        a->lhist[a->lh_pos] = (float)a->sect;
        a->lh_pos = (a->lh_pos + 1) % AUTO_LHIST;
        if (a->lh_n < AUTO_LHIST) a->lh_n++;
        a->lh_next = n + (long long)lround(1000 / hop);
        float v[AUTO_LHIST]; int m = a->lh_n;
        memcpy(v, a->lhist, sizeof(float) * m);
        for (int x = 1; x < m; x++) { float t = v[x]; int y = x - 1; while (y >= 0 && v[y] > t) { v[y + 1] = v[y]; y--; } v[y + 1] = t; }
        a->p50 = v[m / 2]; a->p70 = v[(int)(0.7 * (m - 1))];
    }
    int known = a->lh_n >= 10, fade = known && a->smooth < a->p50 - 12;
    /* over_calm: a drop after a calm part counts as a peak for 20 s; after that, the song's own measure decides */
    double over_usual = known ? a->sect - a->p50 : 0;
    double over_calm = a->calm_ready && (n - a->calm_at) * hop < 20000 ? a->mid - a->calm_level : 0;
    int want;
    if (quiet_ms > 700) want = AUTO_SILENT;
    else if (!a->rhythmic) want = AUTO_CALM;
    else if (a->tier == AUTO_PEAK) want = over_calm >= 5 || (known && a->sect >= a->p50 + 0.5) ? AUTO_PEAK : AUTO_GROOVE;
    else want = (known && a->sect >= a->p70 + 0.25 && over_usual >= 1.5) || over_calm > 7 ? AUTO_PEAK : AUTO_GROOVE;
    /* a level that has only just come has to hold a moment before the light leaves it again (RAYE's intro flipped
       between calm, groove and peak every second or two); silence and a drop out of calm are taken at once */
    int tier = a->tier;
    if (want == AUTO_SILENT || a->tier == AUTO_SILENT) tier = want;
    else if (want != a->tier) {
        if (want != a->tier_cand) { a->tier_cand = want; a->tier_cand_since = n; }
        /* drums coming in for real (strong bass hits) and a drop out of calm are taken at once; bass that comes and
           goes has to hold 2 s, drums stopping 1 s (on top of the ~2 s without a kick that says so); a groove lifting
           to a peak or settling back, 0.75 s */
        int strong = a->bass_act >= fmax(0.6 * a->bass_act_ref, 6.0);
        double hold = want == AUTO_PEAK && over_calm > 7 ? 0
                    : a->tier == AUTO_CALM ? (strong ? 0 : 2000) : want == AUTO_CALM ? 1000 : 750;
        hold *= STYLE[a->intensity].hold;   /* Expressive takes a new level up sooner */
        if ((n - a->tier_cand_since) * hop >= hold) tier = want;
    } else a->tier_cand = a->tier;
    /* drums coming in or dropping out, or the music lifting into a peak, is a new section too; not in the first seconds,
       when the light is only finding its feet, nor in an ending */
    /* a new part only when the old one was one: held 4 s, and a calm part a real one */
    int real = (a->tier != AUTO_CALM || a->calm_real >= 2000) && (n - a->tier_since) * hop >= 4000;
    if (tier != a->tier && tier != AUTO_SILENT && a->tier != AUTO_SILENT && !fade && real && (n - a->last_section) * hop > 2000) {
        a->section_pending = 1; a->drop = tier > a->tier ? 1 : -1; a->last_section = n;
    }
    /* drums coming in after a real calm part: listen to the tempo afresh, open to the tempo held, its double and its
       half (a pad intro gave half the tempo, and the beat kept it once the drums came), less to anything else (opening
       it to every tempo let RAYE's drop take 4/3 of its tempo) */
    if (a->tier == AUTO_CALM && tier >= AUTO_GROOVE && a->calm_real >= 2000 && a->period > 0) {
        double cur = 60000.0 / (a->period * hop), tot = 0;
        for (int i = 0; i < 4; i++) a->bar_acc[i] *= 0.3;   /* where the bar starts: mostly afresh too */
        for (int k = 0; k < AUTO_NT; k++) {
            double bpm = AUTO_BPM_LO + k, v = 0.3 / AUTO_NT;
            for (int m = 0; m < 3; m++) {
                double c = cur * (m == 0 ? 1 : m == 1 ? 2 : 0.5), z = (bpm - c) / 4;
                v += exp(-0.5 * z * z);
            }
            a->tp[k] = v; tot += v;
        }
        for (int k = 0; k < AUTO_NT; k++) a->tp[k] /= tot;
    }
    if (tier != a->tier) a->tier_since = n;
    a->tier = tier;

    /* how far the beat can be trusted: a steady pulse (tconf) that onsets keep meeting (lock). Stargazing's slow part
       and RAYE's 0:20-0:33 have onsets everywhere (lock high) but no steady pulse (tconf 0.1-0.4; offline, RAYE's onsets
       there repeat at no tempo at all, under 0.1 in every band): there the light follows the onsets themselves. */
    double ct = clamp01((a->tconf - TRUST_T0) / 0.4);
    /* ... but a beat already followed is kept through a dip in steadiness while the tempo holds (within 4% of where it
       was steady), for up to BEAT_HOLD_MS of dip. A new part's first seconds and a hi-hat break dip it (Cherry Waves
       1:26, Never Forget You 2:16-2:34: the beat right, steadiness 0-0.3) and the light used to drop the beat for the
       onsets, in guitar noise. Beats that stop meeting onsets still lose it (lock, below). It only keeps a beat: one not
       yet followed still needs steadiness. */
    a->held = 0;
    if (!a->beat_on || a->period <= 0) { a->hold_used = 0; a->hold_period = 0; }
    else if (ct >= 0.5) { a->hold_used = 0; a->hold_period = a->period; }   /* steady: the tempo to hold, and a fresh allowance */
    else if (a->hold_period > 0 && fabs(a->period / a->hold_period - 1) <= 0.04 && a->hold_used * hop < BEAT_HOLD_MS) {
        ct = 0.75; a->held = 1; a->hold_used++;
    }
    double c = a->period > 0 ? ct * clamp01((a->lock - 0.3) / 0.4) : 0;
    a->conf += kf(hop, 1000) * (c - a->conf);
    if (!a->beat_on && a->conf > 0.45) a->beat_on = 1;
    else if (a->beat_on && a->conf < 0.15) a->beat_on = 0;
    int locked = a->beat_on;

    /* is it a voice? A voice's pitch never holds still: vibrato, glides, each note's start and end. A guitar's, a synth's
       or a piano's holds; drums and noise have no pitch to move. The spectrum from 500 Hz to 3.9 kHz on a log-frequency
       grid (20 cents a step), its outline flattened (the average over 420 cents taken off) so only the harmonics' pattern
       is left, is matched against itself a frame earlier (over 1 kHz, up to 80 cents apart) and three frames earlier (up
       to 120 cents): the pitch moved when the pattern lines up best a step or more away, and lines up (> VOICE_MATCH).
       Against five songs' vocal stems this told the voice from guitars, synths and pads far better than how sustained the
       sound is, and sooner. A voice tuned flat (hard autotune) moves only between notes: it counts less. */
    {
        int klo = a->vg_k[0], khi = a->vg_k[AUTO_VG - 1] + 1;
        double fm = 0;
        for (int k = klo; k <= khi; k++) fm += sqrt(bin_power(re, im, k));
        fm = 1e-3 * fm / (khi - klo + 1) + 1e-9;   /* a floor that goes with the level: the volume doesn't matter */
        float raw[AUTO_VG], *g = a->vgrid[n & 3];
        for (int i = 0; i < AUTO_VG; i++) {
            int k = a->vg_k[i];
            double m0 = log(sqrt(bin_power(re, im, k)) + fm);
            double m1 = log(sqrt((double)re[k + 1] * re[k + 1] + (double)im[k + 1] * im[k + 1]) + fm);
            raw[i] = (float)(m0 + (m1 - m0) * a->vg_f[i]);
        }
        for (int i = 0; i < AUTO_VG; i++) {
            double sum = 0;
            for (int j = i - VOICE_FLAT; j <= i + VOICE_FLAT; j++) sum += raw[j < 0 ? 0 : j >= AUTO_VG ? AUTO_VG - 1 : j];
            g[i] = (float)(raw[i] - sum / (2 * VOICE_FLAT + 1));
        }
        int mv = (n >= 1 && pitch_moved(g, a->vgrid[(n - 1) & 3], 60, 4)) + (n >= 3 && pitch_moved(g, a->vgrid[(n - 3) & 3], 0, 6));
        a->vmove += kf(hop, 30) * (mv / 2.0 - a->vmove);
        a->vpitch += kf(hop, a->vmove > a->vpitch ? 100 : 600) * (a->vmove - a->vpitch);
    }

    /* the voice's range apart from drum hits (the median of each band over ~53 ms): how much of the sound it is, and
       its level against its own recent top, for the light to swell and settle with */
    if (!silent && a->agc_ready) {
        double hv = 0, all = 0;
        for (int b = 0; b < AUTO_VB; b++) {
            float w[AUTO_VMED]; int m = a->vfill;
            for (int k = 0; k < m; k++) w[k] = a->vring[k][b];
            for (int x = 1; x < m; x++) { float t = w[x]; int y = x - 1; while (y >= 0 && w[y] > t) { w[y + 1] = w[y]; y--; } w[y + 1] = t; }
            if (m) hv += w[m / 2];
        }
        for (int b = 0; b < 6; b++) all += grp[b];
        double share = all > 0 ? hv / all : 0;
        a->vshare += kf(hop, 400) * (clamp01(share) - a->vshare);
        double lv = 10 * log10(hv + 1e-12);
        if (a->vceil == 0 || lv > a->vceil) a->vceil += (a->vceil == 0 ? 1 : kf(hop, 150)) * (lv - a->vceil);
        else a->vceil -= 2.0 * hop / 1000;
        if (a->vceil < a->smooth - 10) a->vceil = a->smooth - 10;
        double target = clamp01((lv - (a->vceil - 14)) / 14);
        a->venv += kf(hop, target > a->venv ? 20 : 220) * (target - a->venv);   /* up at once, as the voice does */
    }

    /* what the light does */
    double beat_ms = a->period * hop;
    const Style *st = &STYLE[a->intensity];
    /* pulses shrink with the music as it fades: an ending, a quiet tail */
    double g = known ? clamp01((a->smooth - (a->p50 - 20)) / 12) : 1;
    if (a->swap_at) {                         /* a colour change under way: dim, swap at the bottom, brighten */
        if ((tier != AUTO_CALM && !a->swap_soft) || a->talk) a->swap_at = 0;
        else if (n >= a->swap_at) { a->idx = a->swap_idx; a->swap_at = 0; a->swap_soft = 0; a->env = 0.5; a->amp = st->breath; o.urgent = 1; }
    }
    if (tier == AUTO_SILENT) {
        a->section_pending = 0;
        if (a->idx != home_colour(a)) { a->idx = home_colour(a); a->cpos = 0; }
        a->env = 0;
    } else if (a->talk) {                     /* talk: the main colour, steady */
        a->section_pending = 0;
        if (a->idx != home_colour(a) && (n - a->last_change) * hop >= 250) { a->idx = home_colour(a); a->cpos = 0; a->last_change = n; o.urgent = 1; }
        a->env = 0;
    } else if (a->section_pending && fade) {
        a->section_pending = 0;
    } else if (a->section_pending && (beat || !locked || st->now) && (n - a->last_change) * hop >= st->settle_ms) {   /* never a flash of
                                                  colour; Expressive's lands at once, the others' on the next beat */
        a->scene++;
        build_cycle(a);
        if (a->drop >= 0) {                    /* a new part, or the music lifting: the most different colour, at full
                                                  brightness, at once (NFY's 1:32, "that blue part was AMAZING", is one
                                                  at the same loudness: a slow swap there lost it) */
            a->idx = contrast_colour(a);
            a->env = st->section; a->amp = st->section; a->swap_at = 0;
        } else {                               /* it falls back: a new colour without a flash (dim, swap, brighten) */
            int keep = a->idx; a->swap_idx = contrast_colour(a); a->idx = keep;
            a->swap_at = n + (long long)lround(fmax(SWAP_MS, 0.18 * beat_ms) / hop); a->swap_soft = 1;
        }
        a->section_pending = 0; a->beats_in_scene = a->bars_in_scene = 0; a->last_change = n;
        o.section = 1; o.urgent = 1;
    } else if (beat && locked) {
        a->beats_in_scene++;
        if (o.downbeat) a->bars_in_scene++;
        /* colour on the bar: every N bars when calm and in a groove; at a peak every N beats, on the bar's strong beats,
           or every bar when that would come quicker than min_ms */
        int every = st->peak_beats;
        if (every < 4 && every * beat_ms < st->min_ms) every = every * 2 < 4 ? every * 2 : 4;
        if (every < 4 && every * beat_ms < st->min_ms) every = 4;
        int from_down = (a->bar_pos - a->down_pos) & 3;
        int step = tier == AUTO_CALM ? o.downbeat && a->bars_in_scene % st->calm_bars == 0
                 : tier == AUTO_GROOVE ? (st->groove_beats >= 4 ? o.downbeat && a->bars_in_scene % (st->groove_beats / 4) == 0
                                                                : from_down % st->groove_beats == 0)
                 : every >= 4 ? o.downbeat && a->bars_in_scene % (every / 4) == 0
                 : from_down % every == 0;
        if (fade || a->miss_run >= 2) step = 0;
        /* a beat only kept through a dip (held) may be the wrong one for this part (Stargazing's slow part, at half the
           tempo): its pulses stay on it, but the colour moves no faster than it would following the onsets */
        if (a->held && (n - a->last_change) * hop < (tier == AUTO_PEAK ? 1800 : tier == AUTO_GROOVE ? 3500 : 8000)) step = 0;
        if (step && !a->swap_at && n - a->last_change >= 0.75 * a->period && (n - a->last_change) * hop >= 0.9 * st->min_ms) {
            if (tier == AUTO_CALM && st->dip) { a->swap_idx = next_colour(a); a->swap_at = n + (long long)lround(fmax(SWAP_MS, 0.18 * beat_ms) / hop); }
            else a->idx = next_colour(a);
            a->last_change = n;
        }
        /* the pulse: as big as the tier gives, times how strong this beat of the bar usually is, and how far the beat can
           be trusted; checked against the onset when it comes (check_beats) */
        double hmax = fmax(fmax(a->hit[0], a->hit[1]), fmax(a->hit[2], a->hit[3]));
        double accent = hmax > 0.05 ? 0.8 + 0.4 * a->hit[a->bar_pos] / hmax : 1;   /* 0.8 .. 1.2 */
        double trust = 0.8 + 0.2 * clamp01((a->conf - 0.15) / 0.5);
        if (a->miss_run >= 2) trust *= 0.3;   /* two beats in a row with nothing on them: the drums have stopped */
        if (tier == AUTO_CALM) { if (o.downbeat && a->env < 0.5 && !a->swap_at) { a->env = 0.5; a->amp = st->breath * g; } }
        else if (tier == AUTO_GROOVE) { a->env = 1; a->amp = fmin(1, (o.downbeat ? st->groove_down : st->groove_beat) * accent * trust * (1 + 0.5 * (a->swing >= AUTO_LARGE ? 1 : a->swing == AUTO_MEDIUM ? 0.5 : 0))) * g; }
        else { a->env = 1; a->amp = fmin(1, st->peak * accent * trust) * g; }
        for (int q = 0; q < 4; q++) if (a->expect[q] && a->expect_pos[q] == a->bar_pos) a->pulse_e = a->expect[q];
        o.urgent = 1;
    } else if (!locked && o.onset) {          /* no steady beat: follow the strong onsets */
        double gap = (n - a->last_change) * hop, slow = st->loose < 1 ? 2 : 1;
        double size = tier == AUTO_PEAK ? 1 : tier == AUTO_GROOVE ? 0.8 : 0.45 + CALM_LOUD * a->Is;
        if (onset_s > 0.25) { double e = 0.4 + 0.6 * onset_s; if (e > a->env) a->env = e; a->amp = st->onset * size * g; a->pulse_e = 0; o.urgent = 1; }
        if (onset_s > 0.5 && !a->swap_at && !fade && gap > slow * (tier == AUTO_PEAK ? 1800 : tier == AUTO_GROOVE ? 3500 : 8000)) {
            if (tier == AUTO_CALM && st->dip) a->swap_idx = next_colour(a), a->swap_at = n + (long long)lround(SWAP_MS / hop);
            else a->idx = next_colour(a);
            a->last_change = n; o.urgent = 1;
        }
    }
    if (tier == AUTO_CALM && !locked && !a->talk && !a->swap_at && !fade && (n - a->last_change) * hop > 6000.0 * st->calm_bars) {
        if (st->dip) a->swap_idx = next_colour(a), a->swap_at = n + (long long)lround(SWAP_MS / hop);
        else a->idx = next_colour(a);
        a->last_change = n; o.urgent = 1;
    }

    /* how deep the swing goes: 0 Small, 0.5 Medium, 1 Large */
    double deep = a->swing >= AUTO_LARGE ? 1 : a->swing == AUTO_MEDIUM ? 0.5 : 0;
    double tau = (locked ? (tier == AUTO_PEAK ? 0.30 : 0.40) * beat_ms : 160) * st->decay * (1 - 0.15 * deep);
    if (tau < 60) tau = 60;
    a->env *= exp(-hop / tau);
    /* where the light rests: higher in bigger parts, and moving with the loudness. The swell (W, ~0.1 s) leads the
       section's loudness (S, ~3 s), so a voice coming in or a build is seen at once. The deeper the swing, the lower
       it rests and the more of the range the loudness moves it across */
    double W = clamp01((a->swl - a->flo) / span), X = 0.4 * a->S + 0.6 * W;
    double base = tier == AUTO_SILENT ? 0.2 : a->talk ? 0.25
                : tier == AUTO_CALM ? (0.15 - 0.12 * deep + (0.30 + 0.15 * deep) * W) * st->calm_floor
                : tier == AUTO_GROOVE ? (0.30 - 0.24 * deep + (0.30 + 0.10 * deep) * X) * st->floor
                : (0.50 - 0.30 * deep + (0.25 + 0.20 * deep) * X) * st->floor;
    /* the voice: when there is one (its pitch moving) and it's a good part of the sound, the light swells and settles
       with it. Guitars, synths and pads in its range don't (Cherry Waves' guitars moved the light more than any song's
       voice did). With a drum beat to follow, the beat leads: the voice has to be much of the sound to move the light too
       (30-60%; RAYE 1:09, "there should be enough music/beat here to go off that instead of singing"). Without one (an
       intro, a breakdown, a slow part) a quarter is already a voice up front: energy counts a heavy bass for more than it
       sounds */
    if (tier != AUTO_SILENT && !a->talk) {
        double bt = locked ? clamp01((a->conf - 0.15) / 0.45) * (tier == AUTO_CALM ? 0.3 : 1) : 0;   /* calm: no drums to lead */
        double lo = 0.05 + 0.25 * bt, hi = 0.25 + 0.35 * bt;
        double vw = auto_voice(a) * clamp01((a->vshare - lo) / (hi - lo));
        base += st->voice * vw * (a->venv - 0.5);
    }
    if (fade) base = fmin(base, 0.15 + 0.30 * a->Is);
    base = clamp01(base);
    a->base = base;
    o.level = a->swap_at ? clamp01(0.35 * base) : clamp01(base + (1 - base) * a->amp * a->env);
    o.ahead = a->swap_at ? o.level : clamp01(base + (1 - base) * a->amp * a->env * exp(-100 / tau));
    o.rest = base;
    o.idx = a->idx;
    o.beat = beat;
    a->n++;
    return o;
}

/* how sure Auto is that a voice is singing (or talking), 0..1 */
double auto_voice(const Auto *a) { return clamp01((a->vpitch - VOICE_G0) / (VOICE_G1 - VOICE_G0)); }

double auto_bpm(const Auto *a) { return a->period > 0 ? 60000.0 / (a->period * a->hop_ms) : 0; }
