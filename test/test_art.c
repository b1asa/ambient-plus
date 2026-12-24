/*
 * Off-car tests for src/artpal.c: artwork pixels to the lamp's wheel colours.
 *   cc -O1 -o build/test_art test/test_art.c -lm && build/test_art
 */
#include "../src/artpal.c"
#include "../src/wheels.h"
#include <stdlib.h>
#include <time.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static unsigned char pale_kia[64], pale_hy[64];
static void pale_of(const unsigned char *r, const unsigned char *g, const unsigned char *b, unsigned char *p) {
    for (int i = 0; i < 64; i++) { int m = r[i] < g[i] ? r[i] : g[i]; if (b[i] < m) m = b[i]; p[i] = m > 150; }
}

static float hue_deg(int r, int g, int b) { Lab c = lab_srgb(r, g, b); float h = atan2f(c.b, c.a) * 57.29578f; return h < 0 ? h + 360 : h; }
static float hue_diff(float a, float b) { float d = fabsf(a - b); return d > 180 ? 360 - d : d; }

static void hsv(float h, float s, float v, int *r, int *g, int *b) {
    float c = v * s, x = c * (1 - fabsf(fmodf(h / 60.0f, 2) - 1)), m = v - c, rr, gg, bb;
    if (h < 60) { rr = c; gg = x; bb = 0; } else if (h < 120) { rr = x; gg = c; bb = 0; } else if (h < 180) { rr = 0; gg = c; bb = x; }
    else if (h < 240) { rr = 0; gg = x; bb = c; } else if (h < 300) { rr = x; gg = 0; bb = c; } else { rr = c; gg = 0; bb = x; }
    *r = (int)lroundf((rr + m) * 255); *g = (int)lroundf((gg + m) * 255); *b = (int)lroundf((bb + m) * 255);
}

static unsigned char *img(int w, int h, int comp) { return calloc((size_t)w * h * comp, 1); }
static void fill(unsigned char *p, int w, int comp, int x0, int y0, int x1, int y1, int r, int g, int b, int a) {
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        unsigned char *q = p + ((size_t)y * w + x) * comp; q[0] = r; q[1] = g; q[2] = b; if (comp == 4) q[3] = a;
    }
}

static ArtPalette run(const unsigned char *p, int w, int h, int comp, const ArtOpts *o) {
    ArtPalette pal; art_palette(p, w, h, comp, KIA_R, KIA_G, KIA_B, pale_kia, o, &pal); return pal;
}

static void test_solid_hues(void) {
    /* every hue, vivid and muted, lands on a wheel colour of about the same hue */
    const unsigned char *W[2][3] = { { KIA_R, KIA_G, KIA_B }, { HYUNDAI_R, HYUNDAI_G, HYUNDAI_B } };
    unsigned char *pl[2] = { pale_kia, pale_hy };
    const char *nm[2] = { "kia", "hyundai" };
    float worst[2] = { 0, 0 };
    for (int wi = 0; wi < 2; wi++)
        for (int k = 0; k < 36; k++)
            for (int sv = 0; sv < 3; sv++) {
                static const float S[3] = { 1.0f, 0.55f, 0.8f }, V[3] = { 1.0f, 0.75f, 0.45f };
                int r, g, b; hsv(k * 10.0f, S[sv], V[sv], &r, &g, &b);
                unsigned char *p = img(16, 16, 3); fill(p, 16, 3, 0, 0, 16, 16, r, g, b, 255);
                ArtPalette pal; art_palette(p, 16, 16, 3, W[wi][0], W[wi][1], W[wi][2], pl[wi], NULL, &pal);
                CHECK(pal.n == 1, "%s solid %d,%d,%d: %d colours", nm[wi], r, g, b, pal.n);
                if (pal.n) {
                    /* the closest hue the wheel offers outside its pale stretch: some wheels have gaps
                       (Hyundai has nothing vivid between about 82 and 162 degrees) */
                    float want = hue_deg(r, g, b), best = 360;
                    for (int j = 0; j < 64; j++) if (!pl[wi][j]) { float dj = hue_diff(want, hue_deg(W[wi][0][j], W[wi][1][j], W[wi][2][j])); if (dj < best) best = dj; }
                    int i = pal.idx[0];
                    float d = hue_diff(want, hue_deg(W[wi][0][i], W[wi][1][i], W[wi][2][i]));
                    if (d - best > worst[wi]) worst[wi] = d - best;
                    CHECK(d <= best + 20, "%s hue %d (%d,%d,%d) -> #%d (%d,%d,%d): %.0f deg off, the wheel's best is %.0f", nm[wi], k * 10, r, g, b, i, W[wi][0][i], W[wi][1][i], W[wi][2][i], d, best);
                    CHECK(!pl[wi][i], "%s hue %d picked a pale wheel colour #%d", nm[wi], k * 10, i);
                }
                free(p);
            }
    printf("  hue within %.0f deg (kia), %.0f deg (hyundai) of the wheel's closest\n", worst[0], worst[1]);
}

static void test_named(void) {
    struct { const char *what; int r, g, b; float lo, hi; } T[] = {
        { "navy", 20, 30, 80, 230, 290 },      /* blue, not a black-ish pick */
        { "brown", 120, 70, 30, 20, 80 },      /* toward orange */
        { "teal", 0, 128, 128, 170, 230 },
        { "pink", 255, 150, 200, 320, 360 },
        { "olive", 128, 128, 0, 85, 130 },
    };
    for (unsigned t = 0; t < sizeof T / sizeof T[0]; t++) {
        int i = art_nearest_wheel(T[t].r, T[t].g, T[t].b, 50, KIA_R, KIA_G, KIA_B, pale_kia, 1);
        float h = hue_deg(KIA_R[i], KIA_G[i], KIA_B[i]);
        int ok = (h >= T[t].lo && h <= T[t].hi) || (T[t].hi >= 360 && h <= T[t].hi - 360 + 15);
        CHECK(ok, "%s (%d,%d,%d) -> #%d (%d,%d,%d) hue %.0f, want %.0f-%.0f", T[t].what, T[t].r, T[t].g, T[t].b, i, KIA_R[i], KIA_G[i], KIA_B[i], h, T[t].lo, T[t].hi);
    }
}

static void test_two_colours(void) {
    unsigned char *p = img(100, 100, 3);
    fill(p, 100, 3, 0, 0, 100, 70, 30, 60, 220, 255);     /* 70% blue */
    fill(p, 100, 3, 0, 70, 100, 100, 250, 140, 20, 255);  /* 30% orange */
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 2, "blue+orange: %d colours", pal.n);
    if (pal.n == 2) {
        CHECK(hue_diff(hue_deg(KIA_R[pal.idx[0]], KIA_G[pal.idx[0]], KIA_B[pal.idx[0]]), hue_deg(30, 60, 220)) < 30, "dominant is not blue: #%d", pal.idx[0]);
        CHECK(abs(pal.share_pm[0] - 700) <= 30 && abs(pal.share_pm[1] - 300) <= 30, "shares %d/%d, want 700/300", pal.share_pm[0], pal.share_pm[1]);
    }
    free(p);
}

static void test_vivid_accent_beats_muted_area(void) {
    /* 75% dull grey-green, 25% vivid red: the red is the identity colour */
    unsigned char *p = img(100, 100, 3);
    fill(p, 100, 3, 0, 0, 100, 75, 110, 120, 105, 255);
    fill(p, 100, 3, 0, 75, 100, 100, 230, 20, 30, 255);
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n >= 1 && hue_diff(hue_deg(KIA_R[pal.idx[0]], KIA_G[pal.idx[0]], KIA_B[pal.idx[0]]), hue_deg(230, 20, 30)) < 30,
          "vivid red should lead: n=%d first #%d", pal.n, pal.n ? pal.idx[0] : -1);
    free(p);
}

static void test_black_background(void) {
    unsigned char *p = img(100, 100, 3);   /* calloc: black */
    fill(p, 100, 3, 40, 40, 72, 72, 220, 30, 200, 255);   /* ~10% magenta */
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 1 && !pal.achromatic, "black + magenta: n=%d achromatic=%d", pal.n, pal.achromatic);
    if (pal.n) CHECK(hue_diff(hue_deg(KIA_R[pal.idx[0]], KIA_G[pal.idx[0]], KIA_B[pal.idx[0]]), hue_deg(220, 30, 200)) < 30, "not magenta: #%d", pal.idx[0]);
    free(p);
}

static ArtPalette run_hy(const unsigned char *p, int w, int h, int comp, const ArtOpts *o) {
    ArtPalette pal; art_palette(p, w, h, comp, HYUNDAI_R, HYUNDAI_G, HYUNDAI_B, pale_hy, o, &pal); return pal;
}
static int is_white(int i) { return KIA_R[i] == 255 && KIA_G[i] == 255 && KIA_B[i] == 255; }
static int is_warm_white(int i) { return pale_kia[i] && KIA_B[i] < KIA_G[i] && KIA_G[i] <= KIA_R[i]; }   /* #34, #33 */

static float hue_at(int i) { return hue_deg(KIA_R[i], KIA_G[i], KIA_B[i]); }

/* a black-and-white cover: white (or a warm white) first and the most, then two vivid colours that go with it, each
   within 30 degrees of the hue asked for (-1: any); neither like the other */
static void with_company(const char *what, const ArtPalette *p, int warm, float h1, float h2) {
    CHECK(p->n == 3 && p->achromatic, "%s: n=%d achromatic=%d, want white and two colours", what, p->n, p->achromatic);
    if (p->n != 3) return;
    CHECK(warm ? !is_white(p->idx[0]) && is_warm_white(p->idx[0]) : is_white(p->idx[0]), "%s: led by #%d, not its white", what, p->idx[0]);
    CHECK(p->share_pm[0] > p->share_pm[1] + p->share_pm[2] && p->share_pm[0] + p->share_pm[1] + p->share_pm[2] == 1000, "%s: shares %d %d %d",
          what, p->share_pm[0], p->share_pm[1], p->share_pm[2]);
    CHECK(!pale_kia[p->idx[1]] && !pale_kia[p->idx[2]] && p->idx[1] != p->idx[2], "%s: goes with #%d and #%d", what, p->idx[1], p->idx[2]);
    if (h1 >= 0) CHECK(hue_diff(hue_at(p->idx[1]), h1) < 30, "%s: first companion #%d at %.0f degrees, want %.0f", what, p->idx[1], hue_at(p->idx[1]), h1);
    if (h2 >= 0) CHECK(hue_diff(hue_at(p->idx[2]), h2) < 30, "%s: second companion #%d at %.0f degrees, want %.0f", what, p->idx[2], hue_at(p->idx[2]), h2);
}

/* black, white or grey artwork lights white (the Kia wheel's #35 is 255,255,255) with two colours that go with it; the
   Hyundai wheel has no white, so there the preset's own colours apply */
static void test_greyscale(void) {
    unsigned char *p = img(64, 64, 3);
    for (int y = 0; y < 64; y++) fill(p, 64, 3, 0, y, 64, y + 1, y * 4, y * 4, y * 4, 255);
    ArtPalette pal = run(p, 64, 64, 3, NULL);
    with_company("grey gradient", &pal, 0, 262, -1);
    ArtPalette twice = run(p, 64, 64, 3, NULL);
    CHECK(!memcmp(&pal, &twice, sizeof pal), "grey gradient: not deterministic");
    pal = run_hy(p, 64, 64, 3, NULL);
    CHECK(pal.n == 0 && pal.achromatic, "grey gradient on the Hyundai wheel (no white): n=%d achromatic=%d", pal.n, pal.achromatic);
    ArtOpts o; art_default_opts(&o); o.skip_white = 0;
    fill(p, 64, 3, 0, 0, 64, 64, 225, 225, 225, 255);
    pal = run(p, 64, 64, 3, &o);
    with_company("light grey", &pal, 0, 262, 75);           /* a light cover: blue and amber */
    o.max_colors = 1;
    pal = run(p, 64, 64, 3, &o);
    CHECK(pal.n == 1 && is_white(pal.idx[0]) && pal.share_pm[0] == 1000, "one colour only: white: n=%d #%d", pal.n, pal.n ? pal.idx[0] : -1);
    fill(p, 64, 3, 0, 0, 64, 64, 15, 15, 15, 255);
    pal = run(p, 64, 64, 3, NULL);
    with_company("an all-black cover", &pal, 0, 262, 302);  /* a dark one: blue and violet */
    /* warm-tinted greys (old paper, a sepia print, under the grey threshold): a warm white, amber and coral */
    for (int y = 0; y < 64; y++) fill(p, 64, 3, 0, y, 64, y + 1, 40 + y * 3, 36 + y * 3 - y / 6, 30 + y * 3 - y / 3, 255);
    pal = run(p, 64, 64, 3, NULL);
    with_company("warm greys", &pal, 1, 80, 40);
    /* cool greys: the Kia wheel has no cool white, so plain white, with blue and violet */
    for (int y = 0; y < 64; y++) fill(p, 64, 3, 0, y, 64, y + 1, 30 + y * 3, 33 + y * 3, 40 + y * 3, 255);
    pal = run(p, 64, 64, 3, NULL);
    with_company("cool greys", &pal, 0, 262, 302);
    free(p);
}

/* a speck is no colour of the cover's, but on a black-and-white one it's what goes with the white; under 0.3% it isn't */
static void test_speck(void) {
    unsigned char *p = img(100, 100, 3);
    fill(p, 100, 3, 0, 0, 100, 100, 245, 245, 240, 255);
    fill(p, 100, 3, 10, 10, 17, 17, 0, 200, 0, 255);   /* 0.49% green */
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    with_company("white with a 0.5% green speck", &pal, 0, hue_deg(0, 200, 0), -1);
    fill(p, 100, 3, 0, 0, 100, 100, 245, 245, 240, 255);
    fill(p, 100, 3, 10, 10, 13, 13, 0, 200, 0, 255);   /* 0.09% */
    pal = run(p, 100, 100, 3, NULL);
    with_company("ivory with a 0.1% green speck", &pal, 0, 75, 40);
    fill(p, 100, 3, 0, 0, 100, 100, 200, 40, 40, 255);
    fill(p, 100, 3, 10, 10, 17, 17, 0, 200, 0, 255);
    pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 1 && !pal.achromatic, "red with a 0.5%% green speck: n=%d", pal.n);
    free(p);
}

/* as many colours as the cover has different ones: four are four, three stay three, shades of one are three at most */
static void test_as_many_as_it_has(void) {
    static const int four[4][3] = { { 220, 40, 40 }, { 40, 90, 220 }, { 240, 180, 30 }, { 40, 190, 90 } };
    unsigned char *p = img(100, 100, 3);
    fill(p, 100, 3, 0, 0, 100, 100, 14, 15, 20, 255);
    for (int k = 0; k < 4; k++) fill(p, 100, 3, k * 25 + 2, 30, k * 25 + 20, 60, four[k][0], four[k][1], four[k][2], 255);
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 4 && !pal.achromatic, "four colours on black: n=%d", pal.n);
    for (int k = 0; k < 4; k++) {
        float best = 360, want = hue_deg(four[k][0], four[k][1], four[k][2]);
        for (int i = 0; i < pal.n; i++) if (hue_diff(hue_at(pal.idx[i]), want) < best) best = hue_diff(hue_at(pal.idx[i]), want);
        CHECK(best < 30, "four colours on black: (%d,%d,%d) is missing, the nearest is %.0f degrees off", four[k][0], four[k][1], four[k][2], best);
    }
    for (int k = 0; k < 3; k++) fill(p, 100, 3, 0, k * 34, 100, k == 2 ? 100 : k * 34 + 34, four[k][0], four[k][1], four[k][2], 255);
    pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 3, "three colours: n=%d", pal.n);
    /* six blues from cyan-blue to violet-blue take three places, and a red stripe isn't crowded out by them */
    for (int k = 0; k < 6; k++) { int r, g, b; hsv(200 + k * 9.0f, 0.9f, 0.9f, &r, &g, &b); fill(p, 100, 3, 0, k * 17, 100, k == 5 ? 100 : k * 17 + 17, r, g, b, 255); }
    pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n >= 2 && pal.n <= 3, "shades of blue: n=%d", pal.n);
    fill(p, 100, 3, 0, 0, 100, 4, 225, 30, 35, 255);
    pal = run(p, 100, 100, 3, NULL);
    int red = 0;
    for (int i = 0; i < pal.n; i++) if (hue_diff(hue_at(pal.idx[i]), hue_deg(225, 30, 35)) < 30) red = 1;
    CHECK(red, "a 4%% red stripe on shades of blue is lost: n=%d", pal.n);
    free(p);
}

/* small vivid areas on a ground of many muted tones: those take every cluster of the first look, and the small colours
   were averaged into them. Each of four, 3% of the cover, has to be there */
static void test_second_look(void) {
    static const int c[4][3] = { { 30, 170, 70 }, { 210, 40, 160 }, { 40, 80, 220 }, { 235, 130, 30 } };
    unsigned char *p = img(128, 128, 3);
    for (int y = 0; y < 128; y++) for (int x = 0; x < 128; x++) {
        unsigned char *q = p + (y * 128 + x) * 3;
        int v = 20 + (x / 8) * 14, k = (y / 8) % 4;     /* greys leaning four ways, dark to light */
        q[0] = v + (k == 0 ? 16 : 0); q[1] = v + (k == 1 ? 10 : 0); q[2] = v + (k == 2 ? 18 : 0);
    }
    for (int k = 0; k < 4; k++) fill(p, 128, 3, 8 + k * 30, 50, 30 + k * 30, 72, c[k][0], c[k][1], c[k][2], 255);
    ArtOpts o; art_default_opts(&o); o.max_colors = ART_MAXC;      /* room for the ground's own tones and white too */
    ArtPalette pal = run(p, 128, 128, 3, &o);
    for (int k = 0; k < 4; k++) {
        int found = 0;
        for (int i = 0; i < pal.n; i++) if (!pale_kia[pal.idx[i]] && hue_diff(hue_at(pal.idx[i]), hue_deg(c[k][0], c[k][1], c[k][2])) < 30) found = 1;
        CHECK(found, "a 3%% area of (%d,%d,%d) on muted tones is lost: n=%d", c[k][0], c[k][1], c[k][2], pal.n);
    }
    free(p);
}

/* a pastel keeps its hue: pale pink isn't orange */
static void test_pastels(void) {
    static const int c[3][3] = { { 235, 190, 200 }, { 190, 215, 235 }, { 205, 190, 235 } };
    for (int k = 0; k < 3; k++) {
        unsigned char *p = img(32, 32, 3);
        fill(p, 32, 3, 0, 0, 32, 32, c[k][0], c[k][1], c[k][2], 255);
        ArtPalette pal = run(p, 32, 32, 3, NULL);
        CHECK(pal.n >= 1 && hue_diff(hue_at(pal.idx[0]), hue_deg(c[k][0], c[k][1], c[k][2])) < 30, "pastel (%d,%d,%d) -> #%d, %.0f degrees off",
              c[k][0], c[k][1], c[k][2], pal.n ? pal.idx[0] : -1, pal.n ? hue_diff(hue_at(pal.idx[0]), hue_deg(c[k][0], c[k][1], c[k][2])) : 0);
        free(p);
    }
}

/* mostly grey or white with a little colour: white first (it covers most), then the colour; more colour: no white */
static void test_mostly_grey(void) {
    unsigned char *p = img(100, 100, 3);
    for (int y = 0; y < 100; y++) fill(p, 100, 3, 0, y, 100, y + 1, 20 + y * 2, 20 + y * 2, 20 + y * 2, 255);   /* a B&W photo */
    fill(p, 100, 3, 10, 80, 90, 90, 220, 25, 30, 255);   /* an 8% red title */
    ArtPalette pal = run(p, 100, 100, 3, NULL);
    CHECK(pal.n == 2 && !pal.achromatic && is_white(pal.idx[0]) && !pale_kia[pal.idx[1]] && pal.share_pm[0] > pal.share_pm[1],
          "B&W photo + red title: n=%d #%d (%d) #%d", pal.n, pal.n ? pal.idx[0] : -1, pal.n ? pal.share_pm[0] : 0, pal.n > 1 ? pal.idx[1] : -1);
    if (pal.n == 2) CHECK(hue_diff(hue_deg(KIA_R[pal.idx[1]], KIA_G[pal.idx[1]], KIA_B[pal.idx[1]]), hue_deg(220, 25, 30)) < 30, "title not red: #%d", pal.idx[1]);
    ArtOpts o; art_default_opts(&o); o.max_colors = 1;
    pal = run(p, 100, 100, 3, &o);
    CHECK(pal.n == 1 && is_white(pal.idx[0]), "one colour only: white leads: n=%d #%d", pal.n, pal.n ? pal.idx[0] : -1);
    o.max_colors = 2;
    fill(p, 100, 3, 10, 60, 90, 70, 30, 60, 230, 255);   /* and an 8% blue band: white, then the two colours, in 2 */
    pal = run(p, 100, 100, 3, &o);
    CHECK(pal.n == 2 && is_white(pal.idx[0]) && !pale_kia[pal.idx[1]], "full palette: white keeps its place: n=%d #%d #%d",
          pal.n, pal.n ? pal.idx[0] : -1, pal.n > 1 ? pal.idx[1] : -1);
    fill(p, 100, 3, 0, 0, 100, 40, 240, 140, 20, 255);   /* 40% orange as well: a colour cover with a white part */
    pal = run(p, 100, 100, 3, NULL);
    int white = 0; for (int i = 0; i < pal.n; i++) if (pale_kia[pal.idx[i]]) white = 1;
    CHECK(pal.n >= 2 && !white, "a colour cover with a grey part: no white: n=%d", pal.n);
    pal = run_hy(p, 100, 100, 3, NULL);
    white = 0; for (int i = 0; i < pal.n; i++) if (pale_hy[pal.idx[i]]) white = 1;
    CHECK(pal.n >= 1 && !white, "Hyundai: no white: n=%d", pal.n);
    free(p);
}

static void test_noise_merges(void) {
    unsigned char *p = img(120, 120, 3);
    srand(7);
    for (int i = 0; i < 120 * 120; i++) {
        p[i * 3] = 40 + rand() % 21 - 10 + 10; p[i * 3 + 1] = 80 + rand() % 21 - 10; p[i * 3 + 2] = 200 + rand() % 21 - 10;
    }
    ArtPalette pal = run(p, 120, 120, 3, NULL);
    CHECK(pal.n == 1, "noisy blue: %d colours", pal.n);
    free(p);
}

static void test_alpha(void) {
    unsigned char *p = img(50, 50, 4);
    fill(p, 50, 4, 0, 0, 50, 50, 255, 0, 0, 0);        /* transparent red */
    fill(p, 50, 4, 0, 0, 50, 20, 0, 160, 60, 255);     /* opaque green */
    ArtPalette pal; art_palette(p, 50, 50, 4, KIA_R, KIA_G, KIA_B, pale_kia, NULL, &pal);
    CHECK(pal.n == 1 && pal.share_pm[0] == 1000, "transparent pixels should not count: n=%d share=%d", pal.n, pal.n ? pal.share_pm[0] : 0);
    fill(p, 50, 4, 0, 0, 50, 50, 255, 0, 0, 0);
    art_palette(p, 50, 50, 4, KIA_R, KIA_G, KIA_B, pale_kia, NULL, &pal);
    CHECK(pal.n == 0, "all transparent: n=%d", pal.n);
    free(p);
}

static void test_max_colours_and_determinism(void) {
    unsigned char *p = img(160, 160, 3);
    for (int k = 0; k < 8; k++) { int r, g, b; hsv(k * 45.0f, 1, 1, &r, &g, &b); fill(p, 160, 3, k * 20, 0, k * 20 + 20, 160, r, g, b, 255); }
    ArtOpts o; art_default_opts(&o); o.max_colors = 3;
    ArtPalette a = run(p, 160, 160, 3, &o), b = run(p, 160, 160, 3, &o);
    CHECK(a.n == 3, "max_colors 3: got %d", a.n);
    CHECK(!memcmp(&a, &b, sizeof a), "not deterministic");
    o.max_colors = 8; a = run(p, 160, 160, 3, &o);
    CHECK(a.n >= 6, "8 hues, max 8: got %d", a.n);
    for (int i = 0; i < a.n; i++) for (int j = i + 1; j < a.n; j++) CHECK(a.idx[i] != a.idx[j], "duplicate wheel index %d", a.idx[i]);
    free(p);
}

static void test_edges(void) {
    unsigned char px[4] = { 200, 30, 30, 255 };
    ArtPalette pal = run(px, 1, 1, 3, NULL);
    CHECK(pal.n == 1, "1x1: n=%d", pal.n);
    unsigned char *p = img(3000, 1, 3); fill(p, 3000, 3, 0, 0, 3000, 1, 30, 200, 90, 255);
    pal = run(p, 3000, 1, 3, NULL); CHECK(pal.n == 1, "3000x1: n=%d", pal.n); free(p);
    CHECK(art_palette(NULL, 10, 10, 3, KIA_R, KIA_G, KIA_B, pale_kia, NULL, &pal) == 0, "NULL pixels");
    CHECK(art_palette(px, 0, 10, 3, KIA_R, KIA_G, KIA_B, pale_kia, NULL, &pal) == 0, "zero width");
    CHECK(art_palette(px, 1, 1, 2, KIA_R, KIA_G, KIA_B, pale_kia, NULL, &pal) == 0, "2 components");
}

static void test_speed(void) {
    int w = 1500, h = 1500;
    unsigned char *p = img(w, h, 3);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { unsigned char *q = p + ((size_t)y * w + x) * 3; q[0] = x * 255 / w; q[1] = y * 255 / h; q[2] = 128; }
    clock_t t0 = clock();
    ArtPalette pal = run(p, w, h, 3, NULL);
    double ms = (clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    printf("  1500x1500 gradient: %d colours in %.1f ms (host)\n", pal.n, ms);
    CHECK(pal.n >= 2, "gradient: %d colours", pal.n);
    free(p);
}

static void test_bands(void) {
    ArtPalette p; memset(&p, 0, sizeof p);
    p.n = 3; p.idx[0] = 10; p.idx[1] = 20; p.idx[2] = 30; p.share_pm[0] = 600; p.share_pm[1] = 300; p.share_pm[2] = 100;
    int b[8];
    art_assign_bands(&p, 5, b);
    CHECK(b[0] == 10 && b[1] == 10 && b[2] == 10 && b[3] == 20 && b[4] == 30, "5 bands: %d %d %d %d %d", b[0], b[1], b[2], b[3], b[4]);
    art_assign_bands(&p, 2, b);
    CHECK(b[0] == 10 && b[1] == 20, "2 bands: %d %d", b[0], b[1]);
    art_assign_bands(&p, 3, b);
    CHECK(b[0] == 10 && b[1] == 20 && b[2] == 30, "3 bands: %d %d %d", b[0], b[1], b[2]);
    p.n = 1; art_assign_bands(&p, 4, b);
    CHECK(b[0] == 10 && b[3] == 10, "1 colour 4 bands");
    p.n = 0; art_assign_bands(&p, 3, b);
    CHECK(b[0] == -1 && b[2] == -1, "no colours");
    p.n = 4; p.idx[3] = 40; p.share_pm[0] = 970; p.share_pm[1] = 10; p.share_pm[2] = 10; p.share_pm[3] = 10;
    art_assign_bands(&p, 8, b);
    int seen[4] = {0}; for (int i = 0; i < 8; i++) for (int k = 0; k < 4; k++) if (b[i] == p.idx[k]) seen[k]++;
    CHECK(seen[0] == 5 && seen[1] == 1 && seen[2] == 1 && seen[3] == 1, "8 bands, 97%% dominant: %d %d %d %d", seen[0], seen[1], seen[2], seen[3]);
}

static void test_format_parse(void) {
    ArtPalette p; memset(&p, 0, sizeof p);
    p.n = 2; p.idx[0] = 5; p.idx[1] = 63; p.share_pm[0] = 700; p.share_pm[1] = 300;
    p.r[0] = 1; p.g[0] = 2; p.b[0] = 3; p.r[1] = 255; p.g[1] = 128; p.b[1] = 0;
    char line[256]; art_format(&p, line, sizeof line);
    ArtPalette q; CHECK(art_parse(line, &q) == 0 && !memcmp(&p, &q, sizeof p), "round trip: %s", line);
    const char *bad[] = { "ART 1 0 64:100:000000", "ART 9 0", "ART 1 0 5:100:000000 junk", "ART -1 0", "ART 1 2 5:1:000000",
                          "ART 2 0 5:100:000000", "ART 1 0 5:1001:000000", "BOGUS", "ART 1 0 5:-1:000000", "" };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) CHECK(art_parse(bad[i], &q) < 0 && q.n == 0, "accepted bad line '%s'", bad[i]);
    CHECK(art_parse("ART 0 1\n", &q) == 0 && q.n == 0 && q.achromatic == 1, "achromatic empty");
    char d[200]; art_describe(&p, d, sizeof d);
    CHECK(strstr(d, "#5 (70%") && strstr(d, "#63 (30%"), "describe: %s", d);
}

int main(void) {
    pale_of(KIA_R, KIA_G, KIA_B, pale_kia); pale_of(HYUNDAI_R, HYUNDAI_G, HYUNDAI_B, pale_hy);
    test_solid_hues(); test_named(); test_two_colours(); test_vivid_accent_beats_muted_area(); test_black_background();
    test_greyscale(); test_speck(); test_as_many_as_it_has(); test_second_look(); test_pastels(); test_mostly_grey(); test_noise_merges(); test_alpha(); test_max_colours_and_determinism();
    test_edges(); test_speed(); test_bands(); test_format_parse();
    printf("art tests: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
