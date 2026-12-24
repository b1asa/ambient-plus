/*
 * auto — the Auto lighting mode: one setting, nothing to tune.
 *
 * Pure computation (no I/O, no allocation): one FFT frame in per analysis step, the colour and
 * brightness the lamp should show out. What it listens for:
 *   - onsets: spectral flux over 24 log-spaced bands;
 *   - tempo: autocorrelation of the onset curve over the last ~5.5 s, through a comb over the beat's
 *     multiples, a tempo prior (around 115 BPM) and a slowly changing tempo state, so it holds a tempo
 *     instead of jumping between double and half;
 *   - beats: a causal tracker in the style of BTrack (Stark, Davies and Plumbley, 2009): a cumulative
 *     beat score, each beat predicted half a beat ahead, so the light can change on the beat instead of
 *     after hearing it (and a little before it, to make up for the lamp's own delay);
 *   - bars: groups of 4 beats; the first is the beat position with the strongest bass onsets;
 *   - energy: loudness weighted for the ear, scaled per song (automatic gain), fast and slow;
 *   - sections: a sudden change of the sound's spectrum or energy (verse to chorus, a drop, a break).
 * What it does with the colours it's given (the cover's, dominant first, or the owner's own colour
 * with companions that suit it):
 *   - calm passages hold a colour and breathe with the music, a new colour every two bars;
 *   - grooves change colour every bar and pulse on every beat;
 *   - peaks change colour on every beat (every second one when fast) with full accents;
 *   - a new section lands on a contrasting colour at full brightness;
 *   - silence settles softly on the main colour;
 *   - talk (a podcast, a radio host) holds the main colour, steady and low.
 * Without a steady beat (free time, ballads) it follows onsets and loudness instead.
 * Intensity (subtle, balanced, lively) sets how often the colour changes and how big the pulses are; calm
 * passages change colour at the bottom of a short dip (dim, swap, brighten) except in lively, where a new part
 * changes colour at once instead of waiting for the beat. Swing (steady .. large) sets how far the brightness moves:
 * large rests lower between beats and swells further, and sooner, with the loudness.
 */
#ifndef AUTO_H
#define AUTO_H

#define AUTO_NB 24              /* analysis bands, 30 Hz .. 16 kHz, log-spaced */
#define AUTO_HIST 1024          /* frames of onset history: ~11 s at 10.7 ms */
#define AUTO_ACW 512            /* frames the tempo estimate looks at: ~5.5 s */
#define AUTO_BPM_LO 60
#define AUTO_BPM_HI 180
#define AUTO_NT (AUTO_BPM_HI - AUTO_BPM_LO + 1)
#define AUTO_MAXPAL 8
#define AUTO_SEQ 12             /* length of the colour cycle */

enum { AUTO_SILENT, AUTO_CALM, AUTO_GROOVE, AUTO_PEAK };
enum { AUTO_SUBTLE, AUTO_BALANCED, AUTO_LIVELY, AUTO_DRIVING };   /* driving: calmer while driving only, not an owner choice */
enum { AUTO_STEADY, AUTO_SMALL, AUTO_MEDIUM, AUTO_LARGE };         /* brightness changes: how far the light rises and falls */
#define AUTO_LEAD_MIN (-100)    /* ms: the light later than the beat */
#define AUTO_LEAD_MAX 200       /* ms: earlier (at most just under half a beat, whatever is set) */
#define AUTO_LRING 192          /* frames of loudness kept for telling talk from music: ~2 s */
#define AUTO_LHIST 300          /* the song's loudness, one value a second: 5 minutes */
#define AUTO_VB 10              /* the voice's bands: ~320 Hz .. 3.6 kHz */
#define AUTO_VMED 3             /* frames a sound has to last to count as sustained (~32 ms): a drum hit's crack doesn't */
#define AUTO_VG 180             /* the voice's pitch grid: 500 Hz .. 3.9 kHz in 20-cent steps */

typedef struct {
    int n;                      /* colours, 0 = none */
    int idx[AUTO_MAXPAL];       /* wheel indexes, [0] the main colour */
    int share_pm[AUTO_MAXPAL];  /* how much of the cover each stands for (all 0: equal) */
    int given;                  /* in the palette Auto uses: the first `given` are the cover's (or the owner's colour);
                                   the rest Auto added to go with them. The app shows them all. */
} AutoPalette;

typedef struct {
    int idx;                    /* wheel colour to show */
    double level;               /* brightness, 0..1 of the range in use */
    double ahead;               /* where it will be 100 ms on if nothing new comes (a fade's next step), 0..1 */
    double rest;                /* where it rests between beats now, 0..1 */
    int urgent;                 /* on a beat or a section: send now, before anything else */
    int beat, downbeat, section, onset;   /* what happened this frame (logs and tests) */
} AutoOut;

typedef struct {
    /* setup */
    double hop_ms;
    int nfft, lo_bin[AUTO_NB], hi_bin[AUTO_NB];
    int lead;                   /* frames a beat is acted on ahead of its predicted time (negative: after it) */
    double silence_db;
    const unsigned char *wr, *wg, *wb;   /* the 64 lamp colours */
    float wlab[64][3];          /* the wheel in OKLab */
    unsigned char pale[64];
    /* spectrum */
    double lb1[AUTO_NB], lb2[AUTO_NB], fast_lb[6], slow_lb[6];
    int primed;
    /* onsets */
    float odf[AUTO_HIST], cs[AUTO_HIST], low[AUTO_HIST];
    long long n;                /* frames seen */
    double odf_avg, odf_dev;
    long long last_onset;
    /* tempo */
    double tp[AUTO_NT];
    double period;              /* frames per beat; 0 = no tempo yet */
    double tconf;
    int tvotes;                 /* tempo updates in a row that another tempo has clearly led */
    int tempo_rechecked;        /* the tempo state was started again from a full ~3 s window */
    long long heard;            /* frames of music since the last silence reset, gaps under 1 s included */
    int gap_done;               /* this silence has already started a new song */
    long long odf_from;         /* the song's first frame: the tempo looks at no onsets from before it (-1: not yet) */
    int wlen;                   /* cumulative-score window, built for wper */
    double wper;
    float wtab[400];
    /* beats */
    int m0, bcount, have_beat;
    long long expect[4];        /* predicted beat frames still to be checked against the onsets */
    int expect_pos[4];          /* their bar positions */
    double lock;                /* 0..1: how often predicted beats meet an onset */
    double bar_acc[4];
    int bar_pos;                /* bar position of the last beat acted on */
    int down_pos;
    double hit[4];              /* the bar's pattern: how strong the onsets are on each of its beats (what gets accents) */
    long long pulse_e;          /* the predicted frame of the beat the light is pulsing for, to check it really came */
    int miss_run;               /* predicted beats in a row that no onset met: the drums have stopped (an ending, a break) */
    double conf;                /* 0..1: how far the beat can be trusted (a steady pulse that onsets keep meeting) */
    int beat_on;                /* the light follows the beat (with hysteresis on conf) */
    /* energy */
    double inst, smooth, sect, ceil, flo;
    double I, Is, S;
    int agc_ready;
    long long loud_since, quiet_since, sound_frames;
    double bass_str, bass_ref;  /* bass onsets on the beats, now and the song's strongest so far */
    double bass_act, bass_act_ref;   /* bass onsets of any kind, last ~0.6 s; the song's most so far */
    long long last_bass;        /* frame of the last strong bass onset */
    int nov_hi;                 /* frames the spectrum has kept away from where it was */
    double mid;                 /* loudness over the last second */
    int rhythmic;
    double calm_level;          /* the song's loudness in its calm parts */
    int calm_ready;
    long long calm_at;          /* the last frame of a real calm part (not just the light finding its feet) */
    double calm_real;           /* ms of real calm in the current calm part */
    long long tier_since;       /* when the current tier was taken up */
    float lhist[AUTO_LHIST];    /* the song so far: its loudness once a second while there's music */
    int lh_n, lh_pos;
    long long lh_next;
    double p50, p70;            /* its usual loudness, and the loudness only its bigger parts reach */
    int tier_cand;              /* a tier waiting to be taken up, and since when */
    long long tier_cand_since;
    /* voice and other sustained sounds in the voice's range, apart from drum hits */
    float vring[AUTO_VMED][AUTO_VB];
    int vpos, vfill;
    double vshare, venv, vlevel, vceil;
    double bin_hz;              /* Hz a bin of the spectrum */
    short vg_k[AUTO_VG];        /* the pitch grid: the bin under each step, and how far to the next one */
    float vg_f[AUTO_VG];
    float vgrid[4][AUTO_VG];    /* the last four frames on the grid, outline flattened */
    double vmove, vpitch;       /* how often the pitch in the voice's range moves (frames, then held over ~0.6 s) */
    long long hold_used;        /* a followed beat kept through a dip in steadiness: frames of dip used */
    double hold_period;         /* the tempo where it was last steady (0: none) */
    int held;                   /* kept now (traces) */
    double vacc[AUTO_VB];       /* the voice bands' energy summed over the current beat, and the last beat's (amplitudes): */
    float vprev[2][AUTO_VB];    /* the two beats before: a chord changing (against two beats back, where the drums play
                                   the same as now: kick against kick, snare against snare) */
    int vcount, int_pos;        /* frames summed, and the bar position of the beat that started them */
    double chg_avg, bl_avg;     /* usual chord change and bass onset on a beat, to weigh the two bar cues alike */
    double last_chg, last_bl;   /* the last beat checked: its chord change and bass onset (traces) */
    int last_pos, checked;      /* its bar position, and beats checked so far */
    int last_chg_pos;           /* the bar position the last chord cue went to */
    /* sections */
    double nov, nov_prev, nov_ref;
    double s_ring[16]; int s_pos;
    long long last_section;
    int section_pending, drop;
    /* choreography */
    AutoPalette pal;
    int cyc[AUTO_SEQ], ncyc, cpos;
    int scene, tier, idx;
    double env, amp, base;
    long long last_change;
    int beats_in_scene, bars_in_scene;
    int intensity;              /* AUTO_SUBTLE .. AUTO_DRIVING */
    int swing;                  /* AUTO_STEADY .. AUTO_LARGE: Large rests lower and swells wider with the loudness */
    double swl;                 /* loudness for the swell: up in ~80 ms, down in ~400 ms (dB) */
    long long swap_at;          /* a soft colour change: the colour swaps here, at the bottom of a dip (0: none) */
    int swap_idx, swap_soft;    /* swap_soft: a section dropping back (it goes ahead outside calm too) */
    /* talk: speech has gaps between words and no beat; music fills them */
    float lring[AUTO_LRING];
    int lpos, lfill;
    double gaps;                /* share of the last ~2 s well under its loudest (word gaps) */
    int talk;
    long long talk_since, music_since;
} Auto;

/* hop_ms: analysis step; nfft, rate: the FFT's; lead_ms: how early to act on a predicted beat;
   silence_db: RMS below this is silence; wheel: the 64 lamp colours; pale: their pastel stretch */
void auto_init(Auto *a, double hop_ms, int nfft, int rate, int lead_ms, int silence_db,
               const unsigned char *wr, const unsigned char *wg, const unsigned char *wb, const unsigned char *pale);

/* the colours to use: the cover's (n >= 1; `given` of them its own when that's set, else all) or, n == 0, the companions
   of `own` (the owner's colour, a wheel index). With a white among them (a black-and-white cover, which comes with its
   companions, or the owner's white) nothing is added. a->pal.given says which colours were added. */
void auto_set_palette(Auto *a, const AutoPalette *p, int own);

/* one analysis step: the windowed FFT (re, im of nfft bins) and the block's RMS in dBFS */
AutoOut auto_frame(Auto *a, const float *re, const float *im, double db);

/* how early to act on a predicted beat, in ms (AUTO_LEAD_MIN .. AUTO_LEAD_MAX; negative: later), without starting
   over: the slider can move while a song plays */
void auto_set_lead(Auto *a, int lead_ms);

/* AUTO_SUBTLE, AUTO_BALANCED, AUTO_LIVELY, or AUTO_DRIVING out of Park; may change at any frame */
void auto_set_intensity(Auto *a, int intensity);

/* AUTO_STEADY .. AUTO_LARGE (the app's Brightness changes); may change at any frame */
void auto_set_swing(Auto *a, int swing);

/* tempo in BPM (0 = none yet), for logs */
double auto_bpm(const Auto *a);
double auto_voice(const Auto *a);   /* how sure it is that a voice is singing or talking, 0..1 */

#endif
