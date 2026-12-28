/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The light in each mode: Beat, Spectrum and Pulse; Auto and Night Drive; the effects; the gauges. And the meters.
   light_rgb sends the upper light's colour; lower_tick lets the lower light, where there is one, catch up with it. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "ambientd.h"

#define BEAT_GUARD_MS 40        /* least time between two commands of a kind on a beat */
#define EFFECT_TICK_MS 250
#define GAUGE_COLOUR_MS 100     /* least time between two colours of a gauge; twice that where two lights change together */
#define TEST_FLASH_MS 150       /* the timing test: how long each flash lasts, */
#define TEST_BEAT_MS 500        /* with nothing playing, one every so often (120 a minute), */
#define TEST_WAIT_MS 2500       /* and with no beat from Auto for this long, one on each beat as it's heard */
#define PULSE_GAP_MS 900        /* paced: least time from one pulse to the next (every other beat at 120 a minute), and */
#define SETTLE_GAP_MS 1000      /* between two changes of the brightness that aren't a pulse */
#define CALM_GAP_MS 3000        /* without fast light changes: least time between two colours, */
#define CALM_PART_MS 20000      /* before a new part of the song brings one, */
#define CALM_SPARE 10           /* and how many changes that leaves for the next covers */

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void drv_reset(Drv *d) {
    d->idx = 22; d->sent_rgb = d->sent_level = -1;
    d->last_color = d->last_bright = d->flash_until = 0;
    d->test_flash = d->test_beat = -100000;
    d->pulse = 0;
    d->shown = -1;
    d->cover = d->rise_at = d->fall_at = 0;
}

/* ---------- Auto and Night Drive (auto.c does the listening) ---------- */
Auto au;
static long long au_key;
static int au_rate = 48000;

void auto_start(int rate) {
    au_rate = rate;
    auto_init(&au, 1000.0 * FRAMES / rate, NFFT, rate, C.auto_lead_ms, C.silence_db, WR, WG, WB, pale_tab);
    auto_set_swing(&au, C.auto_swing);
    au_key = 0;
}

void auto_live_update(void) {
    auto_set_lead(&au, C.auto_lead_ms);
    auto_set_swing(&au, C.auto_swing);
}

/* the owner's, or the driving style out of Park (calmer while driving); Subtle stays Subtle */
static void auto_intensity_now(void) {
    int want = C.auto_intensity;
    if (C.auto_drive_calm && want > AUTO_SUBTLE && park_state() != 1) want = AUTO_DRIVING;
    if (want != au.intensity) {
        auto_set_intensity(&au, want);
        say("Auto: %s%s", intensity_name(want), want != C.auto_intensity ? " (calmer while driving)" : "");
    }
}

/* how much of the light each Christmas colour gets, per mille: red and green lead, gold and snow are the ornaments
   (Auto's cycle: red green gold snow, red green red green, gold red green snow) */
static const int XMAS_SHARE[4] = { 450, 380, 110, 60 };

/* the cover's colours or, without one, the owner's own colour (a blue when it isn't known) with companions; or
   Christmas's four, which a new part of the song swings between red and green (each looks least like the other) */
static void auto_palette(void) {
    long long key;
    int xmas = christmas();
    if (xmas) key = -(1LL << 40) - christmas_colour(0);     /* apart from the owner's colours; the wheel can change */
    else if (art_active()) {
        unsigned long long u = 1 + (unsigned)art.pal.achromatic;    /* unsigned: wraps instead of overflowing */
        for (int i = 0; i < art.pal.n; i++) u = u * 1000003ULL + (unsigned long long)(art.pal.idx[i] * 1001 + art.pal.share_pm[i]);
        key = (long long)(u >> 2) + 1;      /* positive: the cover's; the owner's colour keys are negative */
    } else key = -3 - (base.valid ? ((long long)base.r << 16 | base.g << 8 | base.b) : 0x2050ff);
    if (key == au_key) return;
    au_key = key;
    AutoPalette p;
    memset(&p, 0, sizeof p);
    int own = -1;
    if (xmas) {
        p.n = 4;
        for (int i = 0; i < 4; i++) { p.idx[i] = christmas_colour(i); p.share_pm[i] = XMAS_SHARE[i]; }
    } else if (key > 0) {
        p.n = art.pal.n > AUTO_MAXPAL ? AUTO_MAXPAL : art.pal.n;
        for (int i = 0; i < p.n; i++) { p.idx[i] = art.pal.idx[i]; p.share_pm[i] = art.pal.share_pm[i]; }
        if (art.pal.achromatic) p.given = 1;    /* the white is the cover's; the others go with it */
    } else {
        int r = base.valid ? base.r : 0x20, g = base.valid ? base.g : 0x50, b = base.valid ? base.b : 0xff;
        own = art_nearest_wheel(r, g, b, 0, WR, WG, WB, pale_tab, 1);
    }
    auto_set_palette(&au, &p, own);
    char b[200];
    int n = snprintf(b, sizeof b, "Auto colours (%s):", xmas ? "Christmas" : key > 0 ? "the cover's" : "the owner's colour and companions");
    for (int i = 0; i < au.pal.n && n < (int)sizeof b - 12; i++)
        n += snprintf(b + n, sizeof b - n, " #%d%s", au.pal.idx[i], i >= au.pal.given ? " (added)" : "");
    say("%s", b);
    art_publish_now();
}

/* art_state's auto= line: Auto's colours (none outside Auto, nor in Night Drive, whose colour is the speed's) */
void auto_colours_line(char *b, int len) {
    b[0] = 0;
    if (!is_auto() || night_drive()) return;
    if (!au.wr) auto_start(au_rate);        /* not listening yet: the colours are known all the same */
    auto_palette();
    int n = snprintf(b, len, "%d", au.pal.given);
    for (int i = 0; i < au.pal.n && n > 0 && n < len - 12; i++) n += snprintf(b + n, len - n, " %d:%d", au.pal.idx[i], au.pal.share_pm[i]);
}

static int brightest_wheel(void) {      /* for the timing test's flashes */
    int best = 0;
    double bv = -1;
    for (int i = 0; i < 64; i++) {
        double y = 0.2126 * WR[i] + 0.7152 * WG[i] + 0.0722 * WB[i];
        if (y > bv) { bv = y; best = i; }
    }
    return best;
}

static void send_rgb_key(Drv *d, int key, long long t) {
    light_rgb(key >> 16 & 0xff, key >> 8 & 0xff, key & 0xff, 0);
    rate_note(t);
    d->sent_rgb = key;
    d->last_color = t;
}

static void send_level(Drv *d, int level, long long t) {
    light_bright_raw(level + 1, 0);
    rate_note(t);
    d->sent_level = level;
    d->last_bright = t;
}

/* Auto, Christmas and Night Drive without fast light changes: one level, and a new colour for a new cover and for a new part
   of the song (in Night Drive for the next step of the speed) */
static void drive_calm(Drv *d, const AutoOut *o, long long t) {
    int idx = d->shown;
    if (night_drive()) idx = o->idx;
    else if (idx < 0 || d->cover != au_key) idx = au.pal.n ? au.pal.idx[0] : o->idx;
    else if (o->section && t - d->last_color >= CALM_PART_MS && change_room() > CALM_SPARE) {
        idx = o->idx;
        for (int i = 0; i < au.pal.n && idx == d->shown; i++) idx = au.pal.idx[i];
    }
    int key = wheel_rgb(idx);
    if (key == d->sent_rgb) { d->shown = idx; d->cover = au_key; }
    else if ((d->sent_rgb < 0 || t - d->last_color >= CALM_GAP_MS) && rate_ok(t, 1)) {
        send_rgb_key(d, key, t);
        d->shown = idx;
        d->cover = au_key;
        if (C.debug) say("colour #%d%s", idx, o->section ? " for a new part" : "");
        if (pending_pid) return;
    }
    if (C.bright_max != d->sent_level && rate_ok(t, 1)) send_level(d, C.bright_max, t);
}

/* Fast light changes, paced: a pulse is two changes, up on the beat and down after it, so not every beat gets one. The
   bar's first beat does, after its colour; the third where that leaves enough for the next bar, and in slow songs any. */
static void drive_paced(Drv *d, const AutoOut *o, int want, int rest, long long t) {
    double beat = au.period * au.hop_ms;
    int key = wheel_rgb(o->idx), colour = lower_is_ours() ? 2 : 1;
    if (key != d->sent_rgb && (o->urgent || t - d->last_color >= SETTLE_GAP_MS) && rate_ok(t, 1)) {
        send_rgb_key(d, key, t);
        if (C.debug >= 2) say("colour #%d%s", o->idx & 63, o->urgent ? " on the beat" : "");
        if (pending_pid) return;
    }
    if (d->fall_at) {
        if (t < d->fall_at) return;
        if (rest != d->sent_level && !rate_ok(t, 1)) return;
        if (rest != d->sent_level) send_level(d, rest, t);
        d->fall_at = 0;
        return;
    }
    if (o->urgent && want > d->sent_level && want >= rest + 2) {
        int at = (au.bar_pos - au.down_pos) & 3, ok = 0;
        double left = change_room() - 2;
        if (o->section || o->downbeat || !o->beat) ok = left >= 0 && t - d->rise_at >= PULSE_GAP_MS / 2;
        else if (at == 2 || beat >= PULSE_GAP_MS) ok = left >= 0 && left + C.fast_rate * (4 - at) * beat / 1000 >= 2 + colour;
        if (!ok || !rate_ok(t, 1)) return;
        send_level(d, want, t);
        d->rise_at = t;
        d->fall_at = t + clampi(beat > 0 ? (int)(0.45 * beat) : 300, 200, 450);
        return;
    }
    if (d->sent_level < 0 || (abs(rest - d->sent_level) >= 2 && t - d->last_bright >= SETTLE_GAP_MS && change_room() >= 2 + colour))
        if (rate_ok(t, 1)) send_level(d, rest, t);
}

static void drive_auto(Drv *d, Ana *a, Frame f, long long t) {
    static long long last_info = -100000;
    static int last_checked, last_talk, last_tier = -1;
    static const char *tiers[] = { "silence", "calm", "groove", "peak" };
    auto_palette();
    auto_intensity_now();
    AutoOut o = auto_frame(&au, a->re, a->im, f.db);
    if (timing_test()) {    /* the app's timing test: the brightest colour, full on every beat Auto acts on, low between. Auto
                               takes 4 to 15 s to find a click track's beat: until then, on the beats as they are heard */
        int w = brightest_wheel();
        if (o.beat) d->test_beat = t;
        int flash = o.beat || (f.beat && t - d->test_beat > TEST_WAIT_MS);
        if (paced() && t - d->test_flash < PULSE_GAP_MS) flash = 0;
        if (flash) d->test_flash = t;
        if (g_dry && o.beat) say("AUTO beat t=%lld", t);
        int want = t - d->test_flash < TEST_FLASH_MS ? 10 : 1;
        reap();
        if (pending_pid) return;
        int key = wheel_rgb(w);
        if (key != d->sent_rgb && rate_ok(t, 1)) { send_rgb_key(d, key, t); if (pending_pid) return; }
        if (want != d->sent_level && (flash || t - d->last_bright >= 140) && rate_ok(t, flash)) send_level(d, want, t);
        return;
    }
    int trace = g_dry && getenv("AP_AUTO_TRACE");
    if (o.section && C.debug) say("auto: new section%s: colour #%d", au.drop ? " (energy jump)" : "", o.idx);
    if (trace && t / 1000 != (t - 11) / 1000)
        say("AUTO trace t=%lld %s %.1f BPM %+.1f dB on usual, %+.1f dB on calm, gaps %.2f, lock %.2f, rhythmic %d, tconf %.2f, "
            "beat trust %.2f%s%s, voice %.2f (pitch moving %.2f), %.2f of the sound, swell %.2f, bar %.1f %.1f %.1f %.1f (first %d, now %d)",
            t, tiers[au.tier], auto_bpm(&au), au.lh_n >= 10 ? au.sect - au.p50 : 0, au.calm_ready ? au.sect - au.calm_level : 0,
            au.gaps, au.lock, au.rhythmic, au.tconf, au.conf, au.beat_on ? " (following it)" : "", au.held ? " (kept through a dip)" : "",
            auto_voice(&au), au.vpitch, au.vshare, au.venv, au.bar_acc[0], au.bar_acc[1], au.bar_acc[2], au.bar_acc[3], au.down_pos, au.bar_pos);
    if (C.debug && (t - last_info >= 10000 || t < last_info)) {
        last_info = t;
        say("auto: %.0f BPM, beat lock %.2f, %s, energy %.2f", auto_bpm(&au), au.lock, tiers[au.tier], au.S);
    }
    if (g_dry && o.beat) say("AUTO beat%s t=%lld", o.downbeat ? " bar" : "", t);
    if (trace && au.checked != last_checked) {
        last_checked = au.checked;
        say("AUTO checked t=%lld position %d, bass %.1f (usual %.1f); position %d, chord change %.3f (usual %.3f)", t, au.last_pos,
            au.last_bl, au.bl_avg, au.last_chg_pos, au.last_chg, au.chg_avg);
    }
    if (g_dry && o.section) say("AUTO section t=%lld", t);
    if (au.talk != last_talk) { last_talk = au.talk; if (g_dry || C.debug) say("AUTO talk %s t=%lld", au.talk ? "on" : "off", t); }
    if (g_dry && au.tier != last_tier) {
        last_tier = au.tier;
        say("AUTO tier %s t=%lld (bass %.1f of %.1f, lock %.2f, %+.1f dB on usual, %+.1f dB on calm, energy %.2f)", tiers[au.tier], t,
            au.bass_act, au.bass_act_ref, au.lock, au.lh_n >= 10 ? au.sect - au.p50 : 0, au.calm_ready ? au.sect - au.calm_level : 0, au.S);
    }
    if (night_drive()) {
        double v = night_speed();
        o.idx = speed_light_index(v < 0 ? 0 : v, d->shown);     /* no reading yet: the low-speed colour */
    }
    int span = C.bright_max - C.bright_min;
    int want = C.bright_min + (int)lround(o.level * span);
    reap();
    if (pending_pid) return;    /* a service call (no helper) still on its way: one at a time */
    if (!C.fast_changes) { drive_calm(d, &o, t); return; }
    if (paced()) { drive_paced(d, &o, want, C.bright_min + (int)lround(o.rest * span), t); return; }
    int key = wheel_rgb(o.idx);
    if (key != d->sent_rgb && (o.urgent || t - d->last_color >= 80) && rate_ok(t, o.urgent)) {
        send_rgb_key(d, key, t);
        if (C.debug >= 2) say("colour #%d%s", o.idx & 63, o.urgent ? " on the beat" : "");
        if (pending_pid) return;
    }
    /* Brighter goes out sooner than dimmer (a voice or an onset coming in shows at once). A fade goes in few deep steps,
       each to where it will be 100 ms on, and only 2 levels or more at a time unless it's where the light rests: the
       lamp takes 10 commands a second, a beat's colour and rise take two, and small steps spent the rest. */
    int ahead = C.bright_min + (int)lround(o.ahead * span);
    int rest = C.bright_min + (int)lround(o.rest * span);
    if (!o.urgent && want < d->sent_level && d->sent_level >= 0) {
        if (ahead < want) want = ahead < rest ? (rest < want ? rest : want) : ahead;
        if (d->sent_level - want < 2 && want > rest) want = d->sent_level;
    }
    if (want != d->sent_level && (o.urgent || t - d->last_bright >= (want > d->sent_level ? 40 : 100)) && rate_ok(t, o.urgent))
        send_level(d, want, t);
}

/* ---------- Beat, Spectrum, Pulse ---------- */
/* paced: up on a beat and down after it. In Pulse it stays up longer with more Glow */
static void pulse_paced(Drv *d, int beat, long long t) {
    if (d->fall_at) {
        if (t < d->fall_at || !rate_ok(t, 1)) return;
        send_level(d, C.bright_min, t);
        d->fall_at = 0;
    } else if (beat && t - d->rise_at >= PULSE_GAP_MS && change_room() >= 2 && rate_ok(t, 1)) {
        send_level(d, C.bright_max, t);
        d->rise_at = t;
        d->fall_at = t + (strcmp(C.mode, "pulse") ? clampi(C.flash_ms, 150, 500) : 150 + 3 * C.pulse_decay);
    } else if (d->sent_level < 0 && rate_ok(t, 1)) send_level(d, C.bright_min, t);
}

static void drive_plain(Drv *d, Ana *a, Frame f, long long t) {
    int beat = f.beat, slow = paced();
    if (beat && C.flash_on_beat && !slow) d->flash_until = t + C.flash_ms;
    int flashing = t < d->flash_until;
    int pulse = !strcmp(C.mode, "pulse"), use_art = art_active();
    int key = -1, level, idx = -1;
    if (!strcmp(C.mode, "spectrum")) {
        if (a->sel >= 0 && use_art) { idx = art_band_colour(a->sel); key = idx >= 0 ? wheel_rgb(idx) : -1; }
        else if (a->sel >= 0) key = C.band[a->sel].rgb;
        else { idx = d->idx; key = wheel_rgb(idx); }
        level = flashing ? C.bright_max : ana_level(a, f.db);
    } else if (pulse) {
        double keep = pow(C.pulse_decay / 100.0, a->block_ms / 100);
        double hit = f.ratio > 1 ? (f.ratio - 1) / (C.sensitivity / 100.0 - 1 + 1e-6) : 0;
        if (hit > 1) hit = 1;
        d->pulse *= keep;
        if (hit > d->pulse) d->pulse = hit;
        if (beat) d->pulse = 1;
        idx = use_art ? art.pal.idx[0] : C.pulse_color;   /* -1: the owner's colour stays; -2: the car's drive-mode colour */
        key = idx >= 0 ? wheel_rgb(idx) : -1;
        level = C.bright_min + (int)lround((C.bright_max - C.bright_min) * d->pulse);
    } else {
        if (use_art) {
            if (beat) art.pos = (art.pos + 1) % art.pal.n;
            idx = art.pal.idx[art.order[art.pos % art.pal.n]];
        } else {
            if (beat) d->idx = wheel_next(d->idx, C.beat_step);
            idx = d->idx;
        }
        key = wheel_rgb(idx);
        level = flashing ? C.bright_max : ana_level(a, f.db);
    }
    reap();
    if (pending_pid) return;
    int beat_iv = C.min_interval_ms < BEAT_GUARD_MS ? C.min_interval_ms : BEAT_GUARD_MS;
    int colour_iv = beat ? beat_iv : C.min_interval_ms;
    if (key >= 0 && key != d->sent_rgb && t - d->last_color >= colour_iv && rate_ok(t, beat)) {
        send_rgb_key(d, key, t);
        if (C.debug) {
            if (!strcmp(C.mode, "spectrum") && a->sel >= 0 && !use_art)
                say("colour from band %d-%d Hz: %d %d %d", C.band[a->sel].lo, C.band[a->sel].hi, key >> 16 & 0xff, key >> 8 & 0xff, key & 0xff);
            else say("colour #%d: %d %d %d%s", idx, key >> 16 & 0xff, key >> 8 & 0xff, key & 0xff, beat ? " on the beat" : "");
        }
        if (pending_pid) return;    /* through service call: the brightness waits for the next block */
    }
    if (slow && (pulse || (C.flash_on_beat && !strcmp(C.mode, "spectrum")))) { pulse_paced(d, beat, t); return; }
    if (slow) {     /* Color Steps' colours take most of the room: its level is steady, or goes with the loudness now and then */
        if (C.flash_on_beat) level = C.bright_max;
        if (d->sent_level < 0 ? rate_ok(t, 1) : abs(level - d->sent_level) >= 2 && t - d->last_bright >= SETTLE_GAP_MS && rate_ok(t, 0))
            send_level(d, level, t);
        return;
    }
    int fast = beat && (flashing || pulse);
    int worth = d->sent_level < 0 || abs(level - d->sent_level) >= 2 || level == C.bright_max || level == C.bright_min || pulse || fast;
    if (level != d->sent_level && worth && t - d->last_bright >= (fast ? beat_iv : C.min_interval_ms) && rate_ok(t, beat))
        send_level(d, level, t);
}

void drive_music(Drv *d, Ana *a, Frame f, long long t) {
    if (mode_waits()) return;
    lower_tick(t, 1);
    if (is_auto()) drive_auto(d, a, f, t);
    else drive_plain(d, a, f, t);
    lower_tick(t, 0);
}

/* ---------- effects: Solid, Alternate, Breathe, Rainbow, Christmas's fairy lights, the timing test's steady flashes ----------
   One cycle: Alternate shows both colours in turn; Breathe goes dim, bright, dim (with two colours, the other one each
   breath, swapped at the dimmest); Rainbow goes once round the wheel, pale colours left out. Brightness is worked out
   every EFFECT_TICK_MS at most, so Breathe sends at most 4 brightness commands a second.
   Christmas, while no music plays: each of its colours glows for XMAS_GLOW_MS, faded in and out so they swap in the
   dark; at the fast speed the glow also twinkles, a tick at full brightness every second or two.
   The timing test, while no music plays: a flash twice a second (once, when paced), so pressing its button always shows.
   Paced, whatever can't be sent is left out, and what shows is always the newest. */
#define XMAS_GLOW_MS 8000
#define XMAS_FADE_MS 1500
#define XMAS_CALM "candles"     /* Christmas without music and without fast light changes: each colour stays XMAS_CALM_MS */
#define XMAS_CALM_MS 120000

static int twinkles(long long tick) {       /* the same tick always gives the same answer: nothing to keep */
    unsigned h = (unsigned)tick * 2654435761u;
    h ^= h >> 15;
    h *= 2246822519u;
    return (h >> 16) % 6 == 0;
}

int effect_period_ms(const char *mode, int speed) {
    static const int alt[3] = { 12000, 6000, 2400 }, br[3] = { 8000, 5000, 2500 }, rb[3] = { 90000, 45000, 20000 };
    speed = clampi(speed, 0, 2);
    if (!strcmp(mode, "christmas")) return XMAS_GLOW_MS;
    if (!strcmp(mode, XMAS_CALM)) return XMAS_CALM_MS;
    if (!strcmp(mode, "timing")) return paced() ? 2 * TEST_BEAT_MS : TEST_BEAT_MS;
    return !strcmp(mode, "alternate") ? alt[speed] : !strcmp(mode, "breathe") ? br[speed] : rb[speed];
}

/* what the light shows t ms into the effect; returns how soon that changes */
int effect_frame(const char *mode, int c1, int c2, int speed, int lo, int hi, long long t, int *idx, int *level) {
    long long T = effect_period_ms(mode, speed);
    int next = 500;
    *idx = c1; *level = hi;
    if (t < 0) t = 0;
    if (!strcmp(mode, "alternate")) {
        long long half = T / 2, k = t / half;
        *idx = (k % 2 && c2 >= 0) ? c2 : c1;
        next = (int)((k + 1) * half - t);
    } else if (!strcmp(mode, "breathe")) {
        long long k = t / T;
        double ph = (double)(t % T) / (double)T;
        *idx = (k % 2 && c2 >= 0) ? c2 : c1;
        *level = lo + (int)lround((hi - lo) * (0.5 - 0.5 * cos(2 * M_PI * ph)));
        next = EFFECT_TICK_MS - (int)(t % EFFECT_TICK_MS);
    } else if (!strcmp(mode, "rainbow")) {
        int path[64], n = 0;
        for (int i = 0; i < 64; i++) if (!wheel_pale(i)) path[n++] = i;
        if (!n) path[n++] = c1;
        long long step = T / n > 0 ? T / n : 1, k = t / step;
        *idx = path[k % n];
        next = (int)((k + 1) * step - t);
    } else if (!strcmp(mode, "christmas")) {
        long long tick = t / EFFECT_TICK_MS;
        int in = (int)(tick * EFFECT_TICK_MS % T), left = (int)T - EFFECT_TICK_MS - in, edge = in < left ? in : left;
        double glow = 0.7 * (edge < XMAS_FADE_MS ? (double)edge / XMAS_FADE_MS : 1);
        if (speed > 1 && edge >= XMAS_FADE_MS && twinkles(tick)) glow = 1;
        *idx = christmas_colour((int)(t / T % 4));
        *level = lo + (int)lround((hi - lo) * glow);
        next = EFFECT_TICK_MS - (int)(t % EFFECT_TICK_MS);
    } else if (!strcmp(mode, XMAS_CALM)) {
        *idx = christmas_colour((int)(t / T % 4));
    } else if (!strcmp(mode, "timing")) {
        int in = (int)(t % T);
        *level = in < TEST_FLASH_MS ? hi : lo;
        next = (in < TEST_FLASH_MS ? TEST_FLASH_MS : (int)T) - in;
    }
    return next > 500 ? 500 : next < 20 ? 20 : next;    /* a settings change is seen within half a second */
}

static struct { char mode[16]; long long t0; int sent_idx, sent_level, dim; } ef;

void effect_forget(void) { ef.mode[0] = 0; ef.dim = -1; }

/* once in a while in the log: why the light is still the owner's */
static int can_take(void) {
    static long long told;
    if (take_ok()) return 1;
    if (!told || now_ms() - told > 600000) say("120 changes an hour is the most without fast light changes: the owner's light stays for now");
    told = now_ms();
    return 0;
}

int effect_step(long long t, int *active) {
    int test = timing_test();
    const char *mode = test ? "timing" : christmas() && !C.fast_changes ? XMAS_CALM : C.mode;
    if (!*active) {
        if (!can_take()) return 500;
        snapshot_base();
        take_over_lamp(1);
        *active = 1;
        effect_forget();
        say("%s effect: the light runs on a timer", mode);
    }
    if (strcmp(ef.mode, mode)) { snprintf(ef.mode, sizeof ef.mode, "%s", mode); ef.t0 = t; ef.sent_idx = ef.sent_level = -1; }
    if (ef.dim != C.gauge_dim) { gauge_dim_apply(); ef.dim = C.gauge_dim; }
    int speed = christmas() && !paced() ? 2 : christmas() ? 1 : C.effect_speed;
    if (speed > 1 && C.auto_drive_calm && park_state() != 1) speed = 1;   /* calmer while driving: medium at most */
    int hi = clampi(C.bright_max, 1, 10), lo = !strcmp(C.mode, "breathe") || christmas() ? clampi(C.bright_min, 1, hi) : hi;
    if (test) { hi = 10; lo = 1; }
    int idx, level, next = effect_frame(mode, test ? brightest_wheel() : C.effect_color1, C.effect_color2, speed, lo, hi, t - ef.t0, &idx, &level);
    check_tick();
    reap();
    if (pending_pid) return 20;     /* the last command is still on its way */
    lower_tick(t, 0);
    if (idx != ef.sent_idx) {
        if (!change_ok(0)) return next < 100 ? next : 100;
        light_rgb(WR[idx], WG[idx], WB[idx], 0);
        lower_tick(t, 0);
        ef.sent_idx = idx;
        return level != ef.sent_level ? 40 : next;
    }
    if (level != ef.sent_level) {       /* paced: one is kept for the next colour, which mustn't come late */
        if (!change_ok(paced() && ef.sent_level >= 0 && strcmp(mode, "timing"))) return next < 100 ? next : 100;
        light_bright_raw(level + 1, 0);
        ef.sent_level = level;
    }
    return next;
}

/* ---------- gauges: Speed, Power, Pedal, Efficiency ---------- */
static struct {
    int sent_idx; long long last_color, last_good, told, eff_at, foot_at; double eff, foot; char bright_key[40];
} G = { -1, 0, 0, 0, 0, 0, 0, 0, "" };

void gauge_forget(void) { G.sent_idx = -1; G.last_color = G.last_good = G.told = G.eff_at = G.foot_at = 0; }

/* the lamp comes from the music or an effect, and is ours already */
void gauge_take(void) { gauge_forget(); G.last_good = now_ms(); G.bright_key[0] = 0; link_sync(); }

/* The pedal as the light shows it: a push at once, a foot that eases off (or trembles) as a fade, a longer one with calmer
   while driving. */
#define PEDAL_PUSH 4            /* percent: more than a foot holding still moves it */
#define PEDAL_FADE_MS 200
#define PEDAL_CALM_MS 500
double pedal_shown(double v, long long t, int calm) {
    double way = 1 - exp(-(double)(t - G.foot_at) / (calm ? PEDAL_CALM_MS : PEDAL_FADE_MS));
    if (!G.foot_at || t < G.foot_at || v - G.foot > PEDAL_PUSH || fabs(v - G.foot) < 0.3) G.foot = v;
    else G.foot += (v - G.foot) * way;
    G.foot_at = t;
    return G.foot;
}

void gauge_brightness_apply(void) {
    gauge_dim_apply();
    int own = !strcmp(C.gauge_brightness, "own");
    if (own) { if (base.valid) light_bright_raw(base.bright, 1); }
    else light_bright_raw(clampi(atoi(C.gauge_brightness), 1, 10) + 1, 1);
    snprintf(G.bright_key, sizeof G.bright_key, "%s %d", C.gauge_brightness, C.gauge_dim);
    say("%s: brightness %s, dimmed in the dark %s", C.mode, own ? "the owner's" : C.gauge_brightness, C.gauge_dim ? "on" : "off");
}

int gauge_step(int *active) {
    long long now = now_ms();
    double v = 0;
    int ok, km = eff_in_km();
    lower_tick(now, 1);
    const char *what = C.mode;
    if (!strcmp(C.mode, "speed")) { ok = read_speed(&v); limit_tick(now); }
    else if (!strcmp(C.mode, "power")) ok = read_power(&v);
    else if (!strcmp(C.mode, "pedal")) ok = read_pedal(&v);
    else {
        what = "efficiency";
        if (!strcmp(C.eff_source, "average") && G.eff_at && now - G.eff_at < 5000) { v = G.eff; ok = 1; }
        else if (!strcmp(C.eff_source, "trip")) {
            int r = trip_eff(&v, km);
            if (r < 0) {
                if (*active) {
                    say("the trip average isn't ready yet (under 0.5 km): the owner's colour until then");
                    restore_base();
                    *active = 0;
                }
                meter_broadcast("eff wait -1\n", 12);
                return 0;
            }
            ok = r;
        } else if ((ok = avg_eff(&v, km))) { G.eff = v; G.eff_at = now; }
    }
    if (!ok) {
        if (*active && now - G.last_good > 15000) {
            say("no %s reading for 15 s: the lights are back to normal", what);
            restore_base();
            *active = 0;
        }
        return 0;
    }
    G.last_good = now;
    int ours = *active || can_take();
    if (!ours) { }
    else if (!*active) {
        snapshot_base();
        take_over_lamp(1);
        *active = 1;
        G.sent_idx = -1;
        gauge_brightness_apply();
        say("%s mode follows the car (now %.1f)", C.mode, v);
    } else {
        char k[40];
        snprintf(k, sizeof k, "%s %d", C.gauge_brightness, C.gauge_dim);
        if (strcmp(k, G.bright_key) && change_ok(1)) gauge_brightness_apply();
    }
    int idx;
    if (!strcmp(C.mode, "speed")) idx = speed_light_index(v, G.sent_idx);
    else if (!strcmp(C.mode, "power")) idx = power_wheel_index(v, G.sent_idx);
    else if (!strcmp(C.mode, "pedal")) idx = pedal_wheel_index(pedal_shown(v, now, C.auto_drive_calm && park_state() != 1), G.sent_idx);
    else idx = gauge_walk(v, C.eff_low / 10.0, C.eff_high / 10.0, C.eff_color_low, C.eff_color_high);
    check_tick();
    reap();
    int apart = C.fast_changes || !G.last_color ? GAUGE_COLOUR_MS * (lower_is_ours() ? 2 : 1) - 5 : CALM_GAP_MS;
    if (ours && idx != G.sent_idx && !pending_pid && now - G.last_color >= apart && rate_ok(now, 1)) {
        light_rgb(WR[idx], WG[idx], WB[idx], 0);
        rate_note(now);
        G.sent_idx = idx;
        G.last_color = now;
        if (C.debug) say("%s %.2f: colour #%d", C.mode, v, idx);
    }
    lower_tick(now, 0);
    if (now - G.told < 240) return 0;       /* the app's numbers: 4 a second are enough to read */
    G.told = now;
    char b[64];
    int n = !strcmp(C.mode, "speed") ? speed_line(b, sizeof b, v, idx)
        : snprintf(b, sizeof b, "%s %.2f %d\n", !strcmp(C.mode, "efficiency") ? "eff" : C.mode, v, idx);
    meter_broadcast(b, n);
    return 0;
}

/* ---------- the meters ---------- */
static int msock = -1, clients[4] = { -1, -1, -1, -1 }, rotate;
static pthread_mutex_t M_lock = PTHREAD_MUTEX_INITIALIZER;

void meter_open(void) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    static const char name[] = METER_SOCKET;
    memcpy(a.sun_path + 1, name, sizeof name - 1);
    socklen_t al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + sizeof name - 1);
    if (P.meter[0]) {   /* the tests' own, a file */
        snprintf(a.sun_path, sizeof a.sun_path, "%s", P.meter);
        unlink(P.meter);
        al = sizeof a;
    }
    if (fd < 0 || bind(fd, (struct sockaddr *)&a, al) || listen(fd, 4)) {
        say("the meter for the app is unavailable: %s", strerror(errno));
        if (fd >= 0) close(fd);
        return;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    msock = fd;
}

/* Called all the time, while a song plays too: takes in the app when it connects, and tells it at once what the lamp
   shows (the lamp's line otherwise only goes out when the lamp changes). The line is sent again every second, so a lost
   one is made good and the app can tell a quiet service from a dead one. */
void meter_tend(void) {
    static long long told;
    if (msock < 0) return;
    for (;;) {
        int c = accept(msock, NULL, NULL);
        if (c < 0) break;
        fcntl(c, F_SETFL, fcntl(c, F_GETFL) | O_NONBLOCK);
        fcntl(c, F_SETFD, FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        pthread_mutex_lock(&M_lock);
        int slot = -1;
        for (int i = 0; i < 4 && slot < 0; i++) if (clients[i] < 0) slot = i;
        if (slot < 0) { slot = rotate; rotate = (rotate + 1) % 4; close(clients[slot]); }
        clients[slot] = c;
        pthread_mutex_unlock(&M_lock);
        history_hello(c);
        told = 0;
    }
    long long now = now_ms();
    if (told && now - told < 1000 && now >= told) return;
    told = now;
    lamp_tell();
    char b[40];     /* seconds until a change that is waiting can go out (0: none is), and Park: 1, 0 or -1 for not known */
    int n = snprintf(b, sizeof b, "changes %d %d\n", change_wait(), park_state());
    meter_broadcast(b, n);
}

void meter_broadcast(const char *b, int n) {
    int flags = MSG_DONTWAIT;
#ifdef MSG_NOSIGNAL
    flags |= MSG_NOSIGNAL;
#endif
    pthread_mutex_lock(&M_lock);
    for (int i = 0; i < 4; i++) {
        if (clients[i] < 0) continue;
        if (send(clients[i], b, n, flags) < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { close(clients[i]); clients[i] = -1; }
    }
    pthread_mutex_unlock(&M_lock);
}

/* to the app, every 100 ms of song: level, loudness reference, peak beat ratio, beats, selected band, each band */
void meter_tick(const Ana *a, Frame f, long long t) {
    static long long last;
    static double peak;
    static int beats;
    if (f.ratio > peak) peak = f.ratio;
    beats += f.beat;
    if (t >= last && t - last < 100) return;
    last = t;
    char b[512];
    int n = snprintf(b, sizeof b, "%.1f %.1f %.2f %d %d %d", f.db, a->ref_db, peak, beats, a->sel, C.nbands);
    for (int i = 0; i < C.nbands && n < (int)sizeof b - 12; i++) n += snprintf(b + n, sizeof b - n, " %.1f", a->bdb[i]);
    b[n++] = '\n';
    meter_broadcast(b, n);
    peak = 0;
    beats = 0;
}

/* debug 2: once a second in the log */
void debug_meter(const Ana *a, Frame f, long long t) {
    static long long last;
    static double peak;
    static int beats;
    if (C.debug < 2) return;
    if (f.ratio > peak) peak = f.ratio;
    beats += f.beat;
    if (t >= last && t - last < 1000) return;
    last = t;
    char b[700];
    int n = snprintf(b, sizeof b, "meter: %.0f dB against %.0f; beat band %d-%d Hz at most %.0f%% of its average, %d beat%s; bands",
                     f.db, a->ref_db, C.beat_low_hz, C.beat_high_hz, peak * 100, beats, beats == 1 ? "" : "s");
    for (int i = 0; i < C.nbands && n < (int)sizeof b - 30; i++)
        n += snprintf(b + n, sizeof b - n, " %s%d-%d:%.0f", i == a->sel ? ">" : "", C.band[i].lo, C.band[i].hi, a->bdb[i]);
    say("%s", b);
    peak = 0;
    beats = 0;
}
