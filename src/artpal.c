/*
 * artpal — album artwork to ambient-light colours. See artpal.h.
 *
 * 1. Sample the picture on a grid of at most GRID x GRID points (a fixed cost, whatever its size).
 * 2. Cluster the cells in OKLab (perceptually even): k-means seeded from the most populated cells
 *    of a coarse OKLab histogram, so the result is deterministic.
 * 3. Score each cluster by its share of the picture and its chroma: a lamp showing grey or brown
 *    reads as dull, so vivid accents can outrank a larger muted area, but a tiny speck can't.
 *    Near-black and grey clusters are never picked as colours, but a black-and-white cover lights
 *    white with one or two colours that go with it (companions), and one that is mostly grey or white
 *    with a small colour accent lights white and the accent (the wheel's white, warm white for a
 *    warm-tinted grey; none on a wheel without a white).
 * 4. Snap each to the lamp's wheel in OKLab: hue kept, chroma boosted, lightness pulled toward
 *    the lamp's own (brightness is a separate control). Plainly different colours are taken first; colours
 *    that land on one index or on neighbours too close to tell apart are one.
 * 5. Look again at the strongly coloured cells alone. On a dark or grey cover, black and grey take most of
 *    the clusters and a smaller colour is averaged into its surroundings; here it gets a cluster of its own.
 * 6. Shades of a colour already taken only fill the palette up to three. So a cover gets four or five colours
 *    when it has that many different ones, and three otherwise.
 *
 * Not reentrant (static scratch, no allocation): the daemon runs it in a short-lived child.
 */
#include "artpal.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define GRID 64
#define KMAX 10
#define ITER 10
#define CHROMA_MIN 0.03f    /* OKLab chroma below this is grey (JPEG noise on greys stays under ~0.01) */
#define DARK_L 0.16f        /* OKLab lightness below this is black, whatever its tint */
#define MERGE_DE 0.035f     /* clusters closer than this are one colour */
#define SAME_DE 0.05f       /* wheel colours closer than this look the same on the lamp */
#define NEUTRAL_MOSTLY 0.30 /* a cover at least this much grey or white (black not counted) ... */
#define COLOUR_FEW 0.20     /* ... with under this much colour lights white beside its colours */
#define TINT_MIN 0.012f     /* greys tinted at least this much (sepia, warm paper) look for a tinted white */
#define STRONG_C 0.06f      /* a cell at least this far from grey is strongly coloured (the second look) */
#define STRONG_PM 25        /* per mille of the picture a colour found only there must cover */
#define DISTINCT_DE 0.10f   /* wheel colours at least this far apart are plainly different: about 30 degrees of hue */
#define FEW 3               /* shades of a colour that is in already only fill a palette up to this many */
#define FAINT_PM 3          /* a black-and-white cover's own small touches of colour count from this much on */
#define LEAN_MIN 0.006f      /* a black-and-white cover's greys lean warm or cool from this much on (its companions) */
#define WHITE_MAXC 0.06f    /* a wheel colour this close to grey is a white (Hyundai's wheel has none) */

typedef struct { float L, a, b; } Lab;

static float lin_lut[256];
static int lut_ready;

static void lut_init(void) {
    if (lut_ready) return;
    for (int i = 0; i < 256; i++) {
        double c = i / 255.0;
        lin_lut[i] = (float)(c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4));
    }
    lut_ready = 1;
}

static Lab lab_lin(float r, float g, float b) {
    float l = 0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b;
    float m = 0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b;
    float s = 0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b;
    l = cbrtf(l); m = cbrtf(m); s = cbrtf(s);
    Lab o = { 0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s,
              1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
              0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s };
    return o;
}

static Lab lab_srgb(int r, int g, int b) {
    lut_init();
    return lab_lin(lin_lut[r & 255], lin_lut[g & 255], lin_lut[b & 255]);
}

static int srgb_of_lin(float c) {
    if (c <= 0) return 0;
    if (c >= 1) return 255;
    double v = c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055;
    return (int)lround(v * 255);
}

static float de2(Lab x, Lab y) { float dl = x.L - y.L, da = x.a - y.a, db = x.b - y.b; return dl * dl + da * da + db * db; }
static float chroma(Lab x) { return sqrtf(x.a * x.a + x.b * x.b); }

void art_default_opts(ArtOpts *o) {
    o->max_colors = 5;
    o->vivid = 50;
    o->skip_white = 1;
    o->min_share_pm = 15;
}

/* the lamp's target for a picture colour: same hue, chroma boosted, lightness pulled toward the lamp's */
static Lab lamp_target(Lab c, int vivid) {
    float C = chroma(c);
    if (C < 1e-6f) return (Lab){ 0.5f * c.L + 0.5f * 0.85f, 0, 0 };
    float C2 = C * (1.0f + vivid / 100.0f * 1.5f);
    if (C2 < 0.09f) C2 = 0.09f;
    if (C < STRONG_C) C2 = 0.15f;   /* a pastel: the wheel's nearest was one of another hue (pink came out orange) */
    if (C2 > 0.32f) C2 = 0.32f;
    Lab t = { 0.45f * c.L + 0.55f * 0.72f, c.a / C * C2, c.b / C * C2 };
    return t;
}

static int nearest(Lab t, const Lab *wheel, const unsigned char *pale, int skip_pale) {
    int best = -1; float bd = 1e9f, tc = chroma(t), wc[64];
    for (int i = 0; i < 64; i++) wc[i] = chroma(wheel[i]);
    for (int i = 0; i < 64; i++) {
        if (skip_pale && pale && pale[i]) continue;
        /* hue counts most, chroma half, lightness little: the lamp has no dark colours (brightness is its
           own control), so a dark or muted colour should land on its hue, not on a nearer lightness */
        float dl = t.L - wheel[i].L, da = t.a - wheel[i].a, db = t.b - wheel[i].b, dc = tc - wc[i];
        float d = 0.05f * dl * dl + (da * da + db * db) - 0.5f * dc * dc;
        if (d < bd) { bd = d; best = i; }
    }
    return best < 0 ? 0 : best;
}

/* the wheel's white for a picture's greys, tinted (a, b: their average) or not: the nearest wheel colour to white, or to
   a white leaning the greys' way, among the near-neutral bright ones; -1 when the wheel has no white */
static int wheel_white(const Lab *wheel, float ta, float tb) {
    Lab t = { 1.0f, 0, 0 };
    if (sqrtf(ta * ta + tb * tb) >= TINT_MIN) { t.a = 2 * ta; t.b = 2 * tb; }
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < 64; i++) {
        if (chroma(wheel[i]) > WHITE_MAXC || wheel[i].L < 0.85f) continue;
        float d = de2(t, wheel[i]);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static void wheel_lab(const unsigned char *wr, const unsigned char *wg, const unsigned char *wb, Lab *out) {
    for (int i = 0; i < 64; i++) out[i] = lab_srgb(wr[i], wg[i], wb[i]);
}

int art_nearest_wheel(int r, int g, int b, int vivid,
                      const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                      const unsigned char *pale, int skip_pale) {
    Lab wheel[64]; wheel_lab(wr, wg, wb, wheel);
    Lab c = lab_srgb(r, g, b);
    return nearest(lamp_target(c, vivid), wheel, pale, skip_pale && chroma(c) >= CHROMA_MIN);
}

void art_oklab(int r, int g, int b, float lab[3]) {
    Lab c = lab_srgb(r, g, b);
    lab[0] = c.L; lab[1] = c.a; lab[2] = c.b;
}

int art_nearest_lab(const float lab[3], const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                    const unsigned char *pale, int skip_pale) {
    Lab wheel[64]; wheel_lab(wr, wg, wb, wheel);
    Lab t = { lab[0], lab[1], lab[2] };
    return nearest(t, wheel, pale, skip_pale);
}

/* scratch: one picture at a time */
static float cell_r[GRID * GRID], cell_g[GRID * GRID], cell_b[GRID * GRID], cell_w[GRID * GRID];
static Lab cell_lab[GRID * GRID];
static int cell_k[GRID * GRID];

typedef struct { Lab c; double w; double lr, lg, lb; float score; int keep; } Clu;

static int strong(int i) { return cell_w[i] > 0 && cell_lab[i].L >= DARK_L && chroma(cell_lab[i]) >= STRONG_C; }

/* the picture's cells (all of them, or the strongly coloured ones only) in at most KMAX clusters; returns how many */
static int cluster(int nc, int strong_only, Clu *cl) {
    static unsigned char use[GRID * GRID];
    for (int i = 0; i < nc; i++) use[i] = strong_only ? strong(i) : cell_w[i] > 0;

    /* seeds: the most populated bins of a coarse OKLab histogram (L 5 x a 8 x b 8) */
    enum { BL = 5, BA = 8, NB = BL * BA * BA };
    static double bw[NB], bL[NB], ba[NB], bb[NB];
    memset(bw, 0, sizeof bw); memset(bL, 0, sizeof bL); memset(ba, 0, sizeof ba); memset(bb, 0, sizeof bb);
    for (int i = 0; i < nc; i++) {
        if (!use[i]) continue;
        Lab c = cell_lab[i];
        int li = (int)(c.L * BL), ai = (int)((c.a + 0.4f) / 0.1f), bi = (int)((c.b + 0.4f) / 0.1f);
        li = li < 0 ? 0 : li >= BL ? BL - 1 : li; ai = ai < 0 ? 0 : ai >= BA ? BA - 1 : ai; bi = bi < 0 ? 0 : bi >= BA ? BA - 1 : bi;
        int k = (li * BA + ai) * BA + bi;
        bw[k] += cell_w[i]; bL[k] += c.L * cell_w[i]; ba[k] += c.a * cell_w[i]; bb[k] += c.b * cell_w[i];
    }
    int K = 0;
    for (; K < KMAX; K++) {
        int top = -1;
        for (int k = 0; k < NB; k++) if (bw[k] > 0 && (top < 0 || bw[k] > bw[top])) top = k;
        if (top < 0) break;
        cl[K].c = (Lab){ (float)(bL[top] / bw[top]), (float)(ba[top] / bw[top]), (float)(bb[top] / bw[top]) };
        bw[top] = 0;
    }

    /* k-means over the cells */
    for (int it = 0; it < ITER; it++) {
        double sL[KMAX] = {0}, sa[KMAX] = {0}, sb[KMAX] = {0}, sw[KMAX] = {0};
        for (int i = 0; i < nc; i++) {
            if (!use[i]) continue;
            int bk = 0; float bd = 1e9f;
            for (int k = 0; k < K; k++) { float d = de2(cell_lab[i], cl[k].c); if (d < bd) { bd = d; bk = k; } }
            cell_k[i] = bk;
            sL[bk] += cell_lab[i].L * cell_w[i]; sa[bk] += cell_lab[i].a * cell_w[i]; sb[bk] += cell_lab[i].b * cell_w[i]; sw[bk] += cell_w[i];
        }
        for (int k = 0; k < K; k++)
            if (sw[k] > 0) cl[k].c = (Lab){ (float)(sL[k] / sw[k]), (float)(sa[k] / sw[k]), (float)(sb[k] / sw[k]) };
    }
    for (int k = 0; k < K; k++) { cl[k].w = 0; cl[k].lr = cl[k].lg = cl[k].lb = 0; }
    for (int i = 0; i < nc; i++) {
        if (!use[i]) continue;
        Clu *c = &cl[cell_k[i]];
        c->w += cell_w[i]; c->lr += cell_r[i] * cell_w[i]; c->lg += cell_g[i] * cell_w[i]; c->lb += cell_b[i] * cell_w[i];
    }

    /* merge near-identical clusters */
    for (int i = 0; i < K; i++) {
        if (cl[i].w <= 0) continue;
        for (int j = i + 1; j < K; j++) {
            if (cl[j].w <= 0 || de2(cl[i].c, cl[j].c) > MERGE_DE * MERGE_DE) continue;
            double t = cl[i].w + cl[j].w;
            cl[i].c = (Lab){ (float)((cl[i].c.L * cl[i].w + cl[j].c.L * cl[j].w) / t), (float)((cl[i].c.a * cl[i].w + cl[j].c.a * cl[j].w) / t),
                             (float)((cl[i].c.b * cl[i].w + cl[j].c.b * cl[j].w) / t) };
            cl[i].lr += cl[j].lr; cl[i].lg += cl[j].lg; cl[i].lb += cl[j].lb; cl[i].w = t; cl[j].w = 0;
        }
    }
    return K;
}

/* marks the clusters that can be a colour and scores them by share and chroma; black, grey and specks never count */
static int score(Clu *cl, int K, double total, int min_pm, double *colour) {
    int n = 0;
    for (int k = 0; k < K; k++) {
        Clu *c = &cl[k];
        c->keep = 0; c->score = 0;
        if (c->w <= 0) continue;
        double share = c->w / total;
        float C = chroma(c->c);
        if (c->c.L < DARK_L || C < CHROMA_MIN || share * 1000 < min_pm) continue;
        if (colour) *colour += c->w;
        float vivid_f = C / 0.12f; if (vivid_f > 1) vivid_f = 1;
        float dark_f = c->c.L < 0.3f ? 0.6f : 1.0f;
        c->score = (float)sqrt(share) * (0.3f + 0.7f * vivid_f) * dark_f;
        c->keep = 1; n++;
    }
    return n;
}

static Clu *best_left(Clu *cl, int K) {     /* the best cluster not taken yet; NULL when none is left */
    Clu *b = NULL;
    for (int k = 0; k < K; k++) if (cl[k].keep && (!b || cl[k].score > b->score)) b = &cl[k];
    if (b) b->keep = 0;
    return b;
}

static int closest(const ArtPalette *out, const Lab *wheel, int idx) {     /* the picked colour most like this one; -1: none */
    int best = -1;
    for (int j = 0; j < out->n; j++)
        if (best < 0 || de2(wheel[out->idx[j]], wheel[idx]) < de2(wheel[out->idx[best]], wheel[idx])) best = j;
    return best;
}

static void add_colour(ArtPalette *out, int idx, int share, const Clu *c) {
    int j = out->n++;
    out->idx[j] = idx; out->share_pm[j] = share;
    out->r[j] = (unsigned char)srgb_of_lin((float)(c->lr / c->w));
    out->g[j] = (unsigned char)srgb_of_lin((float)(c->lg / c->w));
    out->b[j] = (unsigned char)srgb_of_lin((float)(c->lb / c->w));
}

static double hue_of(Lab c) { double h = atan2(c.b, c.a) * 180 / 3.14159265358979; return h < 0 ? h + 360 : h; }

/* the vivid wheel colour nearest this hue (degrees in OKLab) */
static int hue_colour(const Lab *wheel, const unsigned char *pale, double deg) {
    int best = 0; double bd = 1e9;
    for (int i = 0; i < 64; i++) {
        if (pale && pale[i]) continue;
        double d = fabs(hue_of(wheel[i]) - deg);
        while (d > 180) d = fabs(d - 360);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* a hue beside this one, on the side away from green: amber gets coral, blue gets violet */
static double beside(double deg) {
    while (deg < 0) deg += 360;
    while (deg >= 360) deg -= 360;
    return deg <= 142 || deg > 322 ? deg - 40 : deg + 40;
}

/* A black-and-white cover lights white, and white alone is a dull show: up to two colours go with it. First the cover's
   own, when it has a small touch of colour (a title, a sticker: too little to be one of its colours, but the best hint
   there is); else the way its greys lean (sepia: amber and coral; cold greys: blue and violet); else, for plain greys,
   by its lightness: blue and violet for a dark cover, blue and amber (a cool and a warm white, deepened) for a light
   one. White stays the main colour. */
static void companions(ArtPalette *out, int maxc, int nc, double total, double tint_a, double tint_b, const Lab *wheel,
                       const unsigned char *pale) {
    double hue[2]; int n = 0;
    double w[24] = {0}, a[24] = {0}, b[24] = {0}, light = 0;
    for (int i = 0; i < nc; i++) {
        if (cell_w[i] <= 0) continue;
        light += cell_lab[i].L * cell_w[i];
        if (!strong(i)) continue;
        int k = (int)(hue_of(cell_lab[i]) / 15) % 24;
        w[k] += cell_w[i]; a[k] += cell_lab[i].a * cell_w[i]; b[k] += cell_lab[i].b * cell_w[i];
    }
    while (n < 2) {                     /* its touches of colour: the fullest stretch of 45 degrees, then the next */
        int top = -1; double tw = 0;
        for (int k = 0; k < 24; k++) {
            double s = w[(k + 23) % 24] + w[k] + w[(k + 1) % 24];
            if (s > tw) { tw = s; top = k; }
        }
        if (top < 0 || tw / total * 1000 < FAINT_PM) break;
        double sa = 0, sb = 0;
        for (int d = -1; d <= 1; d++) { int k = (top + d + 24) % 24; sa += a[k]; sb += b[k]; w[k] = 0; }
        hue[n++] = hue_of((Lab){ 0, (float)sa, (float)sb });
    }
    if (!n) {
        double tint = sqrt(tint_a * tint_a + tint_b * tint_b);
        if (tint >= TINT_MIN) hue[n++] = hue_of((Lab){ 0, (float)tint_a, (float)tint_b });
        else if (tint >= LEAN_MIN) hue[n++] = tint_b > 0 ? 75 : 262;    /* too weak to name a hue: warm or cool */
        else {
            hue[n++] = 262;
            if (light / total >= 0.5) hue[n++] = 75;
        }
    }
    if (n < 2) hue[n++] = beside(hue[0]);
    static const int share[3] = { 600, 250, 150 };
    out->share_pm[0] = 1000;
    for (int i = 0; i < 2 && out->n < maxc; i++) {
        int idx = hue_colour(wheel, pale, hue[i]), dup = 0;
        for (int j = 0; j < out->n; j++) if (de2(wheel[out->idx[j]], wheel[idx]) <= SAME_DE * SAME_DE) dup = 1;
        if (dup) continue;
        out->idx[out->n] = idx;
        out->n++;
    }
    for (int i = 0; i < out->n && out->n > 1; i++) out->share_pm[i] = share[i];
}

int art_palette(const unsigned char *px, int w, int h, int comp,
                const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                const unsigned char *pale, const ArtOpts *o, ArtPalette *out) {
    memset(out, 0, sizeof *out);
    if (!px || w <= 0 || h <= 0 || (comp != 3 && comp != 4)) return 0;
    lut_init();
    ArtOpts def; if (!o) { art_default_opts(&def); o = &def; }
    int maxc = o->max_colors < 1 ? 1 : o->max_colors > ART_MAXC ? ART_MAXC : o->max_colors;
    int vivid = o->vivid < 0 ? 0 : o->vivid > 100 ? 100 : o->vivid;

    /* 1. point samples on a grid of at most GRID x GRID: true pixel colours (averaging would invent
          blends at every edge between two areas, which then show up as muddy extra colours) */
    int gw = w < GRID ? w : GRID, gh = h < GRID ? h : GRID, nc = gw * gh;
    double total = 0;
    for (int cy = 0; cy < gh; cy++) {
        int y = (int)(((long long)cy * 2 + 1) * h / (2LL * gh));
        for (int cx = 0; cx < gw; cx++) {
            int x = (int)(((long long)cx * 2 + 1) * w / (2LL * gw)), ci = cy * gw + cx;
            const unsigned char *p = px + ((size_t)y * w + x) * comp;
            cell_w[ci] = (comp == 4 && p[3] < 128) ? 0 : 1;
            if (cell_w[ci] <= 0) continue;
            cell_r[ci] = lin_lut[p[0]]; cell_g[ci] = lin_lut[p[1]]; cell_b[ci] = lin_lut[p[2]];
            cell_lab[ci] = lab_lin(cell_r[ci], cell_g[ci], cell_b[ci]);
            total += 1;
        }
    }
    if (total <= 0) { out->achromatic = 1; return 0; }

    /* 2. clusters */
    Clu cl[KMAX];
    int K = cluster(nc, 0, cl);

    /* the greys and whites (not black), pixel by pixel, with their tint: the white a cover with little or no colour
       lights. Counted on the samples, not the clusters, so a pixel on a cluster's edge (where float rounding differs
       between builds: ARMv7 doesn't fuse multiply-adds) can't move the answer */
    double neutral = 0, colour = 0, na = 0, nb = 0, nr = 0, ng = 0, nbl = 0;
    for (int i = 0; i < nc; i++) {
        if (cell_w[i] <= 0) continue;
        Lab c = cell_lab[i];
        if (c.L < DARK_L || chroma(c) >= CHROMA_MIN) continue;
        double wi = cell_w[i];
        neutral += wi; na += c.a * wi; nb += c.b * wi; nr += cell_r[i] * wi; ng += cell_g[i] * wi; nbl += cell_b[i] * wi;
    }

    /* 3. score the colours */
    int nchrom = score(cl, K, total, o->min_share_pm, &colour);

    Lab wheel[64]; wheel_lab(wr, wg, wb, wheel);
    int white = wheel_white(wheel, neutral > 0 ? (float)(na / neutral) : 0, neutral > 0 ? (float)(nb / neutral) : 0);
    unsigned char grey[3] = { 255, 255, 255 };   /* the picture's own grey behind the white, for logs and the app */
    if (neutral > 0) {
        grey[0] = (unsigned char)srgb_of_lin((float)(nr / neutral)); grey[1] = (unsigned char)srgb_of_lin((float)(ng / neutral));
        grey[2] = (unsigned char)srgb_of_lin((float)(nbl / neutral));
    }
    Clu again[KMAX];
    int K2 = cluster(nc, 1, again), more = score(again, K2, total, STRONG_PM, NULL);
    if (!nchrom && !more) {   /* black, white or grey artwork: the lamp's white, and what goes with it; brightness still
                                 follows the music. On a wheel with no white, none (the preset's own colours apply) */
        out->achromatic = 1;
        if (white < 0) return 0;
        out->n = 1; out->idx[0] = white;
        out->r[0] = grey[0]; out->g[0] = grey[1]; out->b[0] = grey[2];
        companions(out, maxc, nc, total, neutral > 0 ? na / neutral : 0, neutral > 0 ? nb / neutral : 0, wheel, pale);
        for (int i = 1; i < out->n; i++) { int w1 = out->idx[i]; out->r[i] = wr[w1]; out->g[i] = wg[w1]; out->b[i] = wb[w1]; }
        return out->n;
    }

    /* 4. best first, snapped to the wheel. Different colours come first: a shade of one that is in already waits, and
       its share counts for that one */
    Clu *shade[KMAX];
    int shades = 0;
    for (Clu *c; out->n < maxc && (c = best_left(cl, K)); ) {
        int idx = nearest(lamp_target(c->c, vivid), wheel, pale, o->skip_white);
        int share = (int)lround(c->w / total * 1000), j = closest(out, wheel, idx);
        float d2 = j < 0 ? 1e9f : de2(wheel[out->idx[j]], wheel[idx]);
        if (d2 >= DISTINCT_DE * DISTINCT_DE) { add_colour(out, idx, share, c); continue; }
        out->share_pm[j] += share;
        if (d2 > SAME_DE * SAME_DE) shade[shades++] = c;    /* else one colour on the lamp */
    }

    /* 5. the second look: what the first one averaged away, when it's plainly another colour */
    for (Clu *c; out->n < maxc && (c = best_left(again, K2)); ) {
        int idx = nearest(lamp_target(c->c, vivid), wheel, pale, o->skip_white), j = closest(out, wheel, idx);
        if (j < 0 || de2(wheel[out->idx[j]], wheel[idx]) >= DISTINCT_DE * DISTINCT_DE)
            add_colour(out, idx, (int)lround(c->w / total * 1000), c);
    }

    /* 6. a cover in shades of one or two colours: the best of them, up to three colours, so the light has somewhere to go */
    for (int i = 0; i < shades && out->n < maxc && out->n < FEW; i++) {
        int idx = nearest(lamp_target(shade[i]->c, vivid), wheel, pale, o->skip_white), j = closest(out, wheel, idx);
        if (de2(wheel[out->idx[j]], wheel[idx]) <= SAME_DE * SAME_DE) continue;
        int share = (int)lround(shade[i]->w / total * 1000);
        if (out->share_pm[j] > share) out->share_pm[j] -= share;
        add_colour(out, idx, share, shade[i]);
    }

    /* mostly grey or white, with a little colour (a black-and-white photo with a red title): white leads, as it covers
       most of the cover, and the colours follow. The last one gives way when the palette is full */
    int has_white = 0;
    for (int i = 0; i < out->n; i++) if (out->idx[i] == white) has_white = 1;
    if (white >= 0 && !has_white && neutral / total >= NEUTRAL_MOSTLY && colour / total < COLOUR_FEW) {
        int n = out->n < maxc ? out->n : maxc - 1;
        for (int i = n; i > 0; i--) {
            out->idx[i] = out->idx[i - 1]; out->share_pm[i] = out->share_pm[i - 1];
            out->r[i] = out->r[i - 1]; out->g[i] = out->g[i - 1]; out->b[i] = out->b[i - 1];
        }
        out->idx[0] = white; out->share_pm[0] = (int)lround(neutral / total * 1000);
        out->r[0] = grey[0]; out->g[0] = grey[1]; out->b[0] = grey[2];
        out->n = n + 1;
    }
    return out->n;
}

void art_assign_bands(const ArtPalette *p, int nb, int *band_idx) {
    if (nb <= 0) return;
    if (!p || p->n <= 0) { for (int i = 0; i < nb; i++) band_idx[i] = -1; return; }
    int n = p->n < nb ? p->n : nb, cnt[ART_MAXC], sum = 0;
    double tot = 0, ideal[ART_MAXC];
    for (int i = 0; i < n; i++) tot += p->share_pm[i] > 0 ? p->share_pm[i] : 1;
    for (int i = 0; i < n; i++) {
        ideal[i] = (p->share_pm[i] > 0 ? p->share_pm[i] : 1) / tot * nb;
        cnt[i] = (int)ideal[i]; if (cnt[i] < 1) cnt[i] = 1;
        sum += cnt[i];
    }
    while (sum > nb) {   /* the colour furthest over its ideal gives a band back */
        int k = -1; for (int i = 0; i < n; i++) if (cnt[i] > 1 && (k < 0 || cnt[i] - ideal[i] > cnt[k] - ideal[k])) k = i;
        if (k < 0) break; cnt[k]--; sum--;
    }
    while (sum < nb) {   /* the colour furthest under its ideal gets one more */
        int k = 0; for (int i = 1; i < n; i++) if (ideal[i] - cnt[i] > ideal[k] - cnt[k]) k = i;
        cnt[k]++; sum++;
    }
    int b = 0;
    for (int i = 0; i < n; i++) for (int j = 0; j < cnt[i] && b < nb; j++) band_idx[b++] = p->idx[i];
    while (b < nb) band_idx[b++] = p->idx[0];
}

void art_describe(const ArtPalette *p, char *buf, int len) {
    if (len <= 0) return;
    if (!p || p->n <= 0) { snprintf(buf, len, "no colours%s", p && p->achromatic ? " (black, white or grey artwork, and no white on this wheel)" : ""); return; }
    int o = snprintf(buf, len, "%s%d colour%s:", p->achromatic ? "white for black, white or grey artwork, " : "", p->n, p->n == 1 ? "" : "s");
    for (int i = 0; i < p->n && o > 0 && o < len; i++)
        o += snprintf(buf + o, len - o, " #%d (%d%%, from %02x%02x%02x)", p->idx[i], (p->share_pm[i] + 5) / 10, p->r[i], p->g[i], p->b[i]);
}

int art_format(const ArtPalette *p, char *buf, int len) {
    int o = snprintf(buf, len, "ART %d %d", p->n, p->achromatic ? 1 : 0);
    for (int i = 0; i < p->n && o > 0 && o < len; i++)
        o += snprintf(buf + o, len - o, " %d:%d:%02x%02x%02x", p->idx[i], p->share_pm[i], p->r[i], p->g[i], p->b[i]);
    return o;
}

/* strict: the line comes from the decoder child, which has handled untrusted bytes */
int art_parse(const char *s, ArtPalette *p) {
    memset(p, 0, sizeof *p);
    int n, ach, used = 0;
    if (sscanf(s, "ART %d %d%n", &n, &ach, &used) != 2 || n < 0 || n > ART_MAXC || (ach != 0 && ach != 1)) return -1;
    s += used;
    for (int i = 0; i < n; i++) {
        int idx, share; unsigned rgb; int u = 0;
        if (sscanf(s, " %d:%d:%6x%n", &idx, &share, &rgb, &u) != 3 || idx < 0 || idx > 63 || share < 0 || share > 1000) {
            memset(p, 0, sizeof *p); return -1;
        }
        s += u;
        p->idx[i] = idx; p->share_pm[i] = share;
        p->r[i] = (rgb >> 16) & 255; p->g[i] = (rgb >> 8) & 255; p->b[i] = rgb & 255;
    }
    while (*s == ' ' || *s == '\n' || *s == '\r') s++;
    if (*s) { memset(p, 0, sizeof *p); return -1; }
    p->n = n; p->achromatic = ach;
    return 0;
}
