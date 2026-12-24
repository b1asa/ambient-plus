/*
 * artpal — album artwork to ambient-light colours.
 *
 * Pure functions, no I/O and no allocation: decoded pixels in, a small palette of the lamp's own
 * 64 wheel colours out. The lamp only takes its factory wheel colours (it silently drops any other
 * RGB), so every colour is snapped to the wheel here, in OKLab, keeping the artwork's hue and
 * boosting its chroma (the lamp's brightness is set separately, so lightness matters less).
 */
#ifndef ARTPAL_H
#define ARTPAL_H

#define ART_MAXC 8          /* most colours a palette holds */

typedef struct {
    int max_colors;         /* 1..ART_MAXC: how many colours to keep */
    int vivid;              /* 0..100: chroma boost before snapping (50 = default) */
    int skip_white;         /* 1: never pick the wheel's pale/white stretch for a chromatic colour */
    int min_share_pm;       /* per mille of the picture a chromatic colour must cover (default 15) */
} ArtOpts;

typedef struct {
    int n;                      /* colours found: 0 = none usable (fall back to the preset's colours) */
    int achromatic;             /* 1 = the picture has (almost) no colour: black, white or grey. Its first colour is then
                                   the wheel's white (warm white for warm greys), and the one or two after it go with
                                   the white; or it has none, on a wheel with no white */
    int idx[ART_MAXC];          /* wheel indexes, best first: [0] is the dominant colour */
    int share_pm[ART_MAXC];     /* per mille of the picture each colour stands for (merged after snapping) */
    unsigned char r[ART_MAXC], g[ART_MAXC], b[ART_MAXC];   /* the picture's own colour behind each, for logs and the app */
} ArtPalette;

void art_default_opts(ArtOpts *o);

/* pixels: rows of w*comp bytes (comp 3 = RGB, 4 = RGBA, alpha < 128 ignored), any size.
   wheel: the 64-colour wheel in use. pale: 64 flags, the wheel's pale stretch. Returns out->n. */
int art_palette(const unsigned char *pixels, int w, int h, int comp,
                const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                const unsigned char *pale, const ArtOpts *o, ArtPalette *out);

/* the wheel index nearest an sRGB colour, for the lamp (hue kept, chroma boosted by vivid 0..100) */
int art_nearest_wheel(int r, int g, int b, int vivid,
                      const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                      const unsigned char *pale, int skip_pale);

/* OKLab of an sRGB colour: lab[0] = L, lab[1] = a, lab[2] = b */
void art_oklab(int r, int g, int b, float lab[3]);

/* the wheel index nearest an OKLab target, by the same hue-first distance the palette uses */
int art_nearest_lab(const float lab[3], const unsigned char *wr, const unsigned char *wg, const unsigned char *wb,
                    const unsigned char *pale, int skip_pale);

/* spread n palette colours over nb bands, low to high: each colour gets bands in proportion to its
   share (at least one each while there are enough bands), the dominant colour on the lowest bands. */
void art_assign_bands(const ArtPalette *p, int nb, int *band_idx);

/* one line, e.g. "3 colours: #12 (61%) #44 (25%) #22 (14%)" */
void art_describe(const ArtPalette *p, char *buf, int len);

/* parse/format the one-line form the decoder child hands back: "ART <n> <achromatic> <idx>:<share>:<rrggbb> ..." */
int art_format(const ArtPalette *p, char *buf, int len);
int art_parse(const char *line, ArtPalette *p);

#endif
