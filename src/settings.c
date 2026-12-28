/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Settings: one file per key in the settings folder, its first line the value. Also the colour wheels. */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "ambientd.h"
#include "wheels.h"

Config C;
int g_dry;
const unsigned char *WR = KIA_R, *WG = KIA_G, *WB = KIA_B;
unsigned char pale_tab[64];
char active_palette[16] = "kia";
static int wheel_seen = -1;     /* palette auto: the wheel the owner's own colour belongs to (-1: none seen) */

#define FACTORY_BANDS "30-150:22:1 150-500:28:2 500-2000:44:4 2000-6000:56:10 6000-16000:8:30"
#define ALT_BANDS "60-700:23:1.5 700-1000:28:0.2 1000-2000:38:0.9 2000-3000:51:4.5 3000-4000:61:1.7 4000-8000:8:20"

/* Brightness changes in Auto and Night Drive: four steps, kept as the low level. Each step's share of the range under
   the top level that the light may dim through; a stored pair reads as the step nearest it. The app uses the same. */
const double SWING_SHARE[4] = {0, 0.4, 0.7, 1.0};

int swing_of(int max, int min) {
    double v = max > 1 ? (double)(max - min) / (max - 1) : 0;
    return v < 0.2 ? AUTO_STEADY : v < 0.55 ? AUTO_SMALL : v < 0.85 ? AUTO_MEDIUM : AUTO_LARGE;
}

int swing_low(int max, int swing) {
    int lo = max - (int)lround(SWING_SHARE[swing] * (max - 1));
    return lo < 1 ? 1 : lo > max ? max : lo;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ---------- reading ---------- */
static const char *cur_dir;
const char *settings_in_use(void) { return cur_dir; }

static int get_text(const char *key, char *out, int len, const char *def) {
    char path[400], line[300];
    snprintf(path, sizeof path, "%s/%s", cur_dir, key);
    if (read_first_line(path, line, sizeof line) || !line[0]) { snprintf(out, len, "%s", def); return 0; }
    snprintf(out, len, "%s", line);
    return 1;
}

static int get_int(const char *key, int def, int lo, int hi) {
    char s[64];
    if (!get_text(key, s, sizeof s, "")) return clampi(def, lo, hi);
    char *p = s, *end;
    while (*p == ' ' || *p == '\t') p++;
    long v = strtol(p, &end, 10);
    if (end == p) v = def;
    return clampi((int)(v < -1000000 ? -1000000 : v > 1000000 ? 1000000 : v), lo, hi);
}

static int parse_bands(const char *text, Band *out) {
    char buf[256];
    snprintf(buf, sizeof buf, "%s", text);
    int n = 0;
    for (char *save = NULL, *tok = strtok_r(buf, " ,\t", &save); tok; tok = strtok_r(NULL, " ,\t", &save)) {
        if (n == MAXBANDS) break;
        Band b = { 0, 0, -1, 0, 1.0 };
        char *p = tok, *e;
        long lo = strtol(p, &e, 10);
        if (e == p || *e != '-') return 0;
        p = e + 1;
        long hi = strtol(p, &e, 10);
        if (e == p || *e != ':') return 0;
        p = e + 1;
        if (*p == '#') {
            for (int i = 1; i <= 6; i++) if (!isxdigit((unsigned char)p[i])) return 0;
            char hex[7];
            memcpy(hex, p + 1, 6); hex[6] = 0;
            b.rgb = (int)strtol(hex, NULL, 16);
            p += 7;
        } else {
            long idx = strtol(p, &e, 10);
            if (e == p || idx < 0 || idx > 63) return 0;
            b.idx = (int)idx;
            p = e;
        }
        if (*p == ':') {
            p++;
            b.boost = strtod(p, &e);
            if (e == p) return 0;
            p = e;
        }
        if (*p || lo < 0 || hi <= lo || hi > 24000 || b.boost < 0) return 0;
        b.lo = (int)lo; b.hi = (int)hi;
        out[n++] = b;
    }
    return n;
}

/* ---------- wheels ---------- */
static int match_make(const char *s) {     /* 1 Hyundai, 0 Kia, -1 nothing known */
    static const char *hy[] = { "neev", "ceev", "ioniq", "ecohmc", "hyundai", NULL };
    static const char *kia[] = { "cvev", "sg2ev", "dl3", "ev6", "ecokia", "kia", NULL };
    for (int i = 0; hy[i]; i++) if (strstr(s, hy[i])) return 1;
    for (int i = 0; kia[i]; i++) if (strstr(s, kia[i])) return 0;
    return -1;
}

static int detect_make(void) {
    static const char *keys[] = { "ro.build.product=", "ro.product.device=", "ro.product.name=", "ro.product.model=",
                                  "ro.build.fingerprint=", "ro.mobis.onebindir=", NULL };
    FILE *f = fopen(P.build_prop, "r");
    if (f) {
        char line[512];
        int found = -1;
        while (found < 0 && fgets(line, sizeof line, f)) {
            for (char *c = line; *c; c++) *c = (char)tolower((unsigned char)*c);
            for (int i = 0; keys[i]; i++)
                if (!strncmp(line, keys[i], strlen(keys[i]))) { found = match_make(line + strlen(keys[i])); break; }
        }
        fclose(f);
        if (found >= 0) return found;
    }
    char path[200], buf[2048];
    snprintf(path, sizeof path, "%s/settings/hmgapi.json", P.hmgapi);
    f = fopen(path, "r");
    if (f) {
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = 0;
        for (size_t i = 0; i < n; i++) buf[i] = (char)tolower((unsigned char)buf[i]);
        int m = match_make(buf);
        if (m >= 0) return m;
    }
    return 0;
}

int wheel_pick(void) {
    if (!strcmp(C.palette, "kia")) return 0;
    if (!strcmp(C.palette, "hyundai")) return 1;
    return wheel_seen >= 0 ? wheel_seen : detect_make();
}

void wheel_use(int hyundai) {
    WR = hyundai ? HYUNDAI_R : KIA_R; WG = hyundai ? HYUNDAI_G : KIA_G; WB = hyundai ? HYUNDAI_B : KIA_B;
    snprintf(active_palette, sizeof active_palette, "%s", hyundai ? "hyundai" : "kia");
    for (int i = 0; i < 64; i++) {
        int m = WR[i] < WG[i] ? WR[i] : WG[i];
        if (WB[i] < m) m = WB[i];
        pale_tab[i] = m > 150;
    }
    for (int i = 0; i < C.nbands; i++) if (C.band[i].idx >= 0) C.band[i].rgb = wheel_rgb(C.band[i].idx);
}

/* palette auto: the owner's own colour is an entry of one wheel only, so it tells the car's make for certain */
void wheel_from_owner(int r, int g, int b) {
    if (strcmp(C.palette, "auto")) return;
    int hy = !strcmp(active_palette, "hyundai");
    int want = wheel_has(1, r, g, b) ? 1 : wheel_has(0, r, g, b) ? 0 : -1;
    if (want < 0 || want == hy) return;
    wheel_seen = want;
    wheel_use(want);
    say("the owner's colour is on the %s wheel: using that wheel", active_palette);
}

int wheel_has(int hyundai, int r, int g, int b) {
    const unsigned char *wr = hyundai ? HYUNDAI_R : KIA_R, *wg = hyundai ? HYUNDAI_G : KIA_G, *wb = hyundai ? HYUNDAI_B : KIA_B;
    for (int i = 0; i < 64; i++) if (wr[i] == r && wg[i] == g && wb[i] == b) return 1;
    return 0;
}

int wheel_pale(int i) { return pale_tab[i & 63]; }
int wheel_rgb(int i) { i &= 63; return WR[i] << 16 | WG[i] << 8 | WB[i]; }

int christmas_colour(int k) { return (WR == HYUNDAI_R ? HYUNDAI_XMAS : KIA_XMAS)[k & 3]; }

int wheel_next(int i, int step) {
    int j = ((i + step) % 64 + 64) % 64;
    for (int tries = 0; tries < 64 && C.skip_white && pale_tab[j]; tries++) j = (j + 1) % 64;
    return j;
}

/* ---------- modes ---------- */
static int mode_is(const char *m) { return !strcmp(C.mode, m); }
int effect_mode(void) { return mode_is("solid") || mode_is("alternate") || mode_is("breathe") || mode_is("rainbow"); }
int gauge_mode(void) { return mode_is("speed") || mode_is("power") || mode_is("pedal") || mode_is("efficiency"); }
int christmas(void) { return mode_is("christmas"); }
int is_auto(void) { return mode_is("auto") || mode_is("nightdrive") || christmas(); }     /* Auto's engine plays the light */
int night_drive(void) { return mode_is("nightdrive"); }
int mode_waits(void) { return !C.fast_changes && !is_auto() && !mode_is("solid") && !mode_is("speed") && !mode_is("efficiency"); }
#define PACED 4                 /* changes a second: with more there's room for a pulse on every beat */
int paced(void) { return C.fast_changes && C.fast_rate <= PACED; }
int pulse_drive_colour(void) { return mode_is("pulse") && C.pulse_color == -2; }

/* the app's timing test, on until the time it asked for, and never for more than 10 minutes */
int timing_test(void) {
    if (!C.lamp_test[0]) return 0;
    long long now = (long long)time(NULL);
    return C.test_until > now && C.test_until - now <= 600;
}

const char *intensity_name(int i) {
    return i == AUTO_SUBTLE ? "subtle" : i == AUTO_LIVELY ? "lively" : i == AUTO_DRIVING ? "driving" : "balanced";
}

/* ---------- load ---------- */
#define CALM_IDLE_S 60          /* a pause shorter than this keeps the light: giving it back and taking it again is 8 commands or more */
static int test_ran;    /* the settings in use were read while the timing test ran: read again when it ends */

void settings_load(const char *dir) {
    cur_dir = dir;
    memset(&C, 0, sizeof C);
    char s[64];
    get_text("palette", C.palette, sizeof C.palette, "auto");
    get_text("preset", C.preset, sizeof C.preset, "standard");
    int alt = !strcmp(C.preset, "repo");
    C.enabled = get_int("enabled", 1, -1000000, 1000000);
    C.debug = get_int("debug", 0, -1000000, 1000000);
    get_text("mode", C.mode, sizeof C.mode, alt ? "spectrum" : "beat");
    C.min_interval_ms = get_int("min_interval_ms", 100, 50, 5000);
    C.max_changes_per_s = get_int("max_changes_per_s", 10, 1, 25);
    C.fast_changes = get_int("fast_changes", 0, -1000000, 1000000) == 1;
    C.fast_rate = get_int("fast_rate", 2, 1, 25);
    if (g_dry && getenv("AP_FAST")) { C.fast_changes = 1; C.fast_rate = clampi(atoi(getenv("AP_FAST")), 1, 25); }   /* the tests' */
    C.speed_low = get_int("speed_low", 0, 0, 300);
    C.speed_high = get_int("speed_high", 80, 0, 300);
    C.speed_color_low = get_int("speed_color_low", 44, 0, 63);
    C.speed_color_high = get_int("speed_color_high", 22, 0, 63);
    C.speed_limit = get_int("speed_limit", -1, -1, 10);     /* the high end: speed_high (-1), or this far over the car's sign */
    get_text("speed_unit", C.speed_unit, sizeof C.speed_unit, "auto");
    C.power_low = get_int("power_low", -50, -300, 400);
    C.power_high = get_int("power_high", 150, -300, 400);
    C.power_color_low = get_int("power_color_low", 0, 0, 63);
    C.power_color_zero = get_int("power_color_zero", 44, 0, 63);
    C.power_color_high = get_int("power_color_high", 22, 0, 63);
    C.pedal_low = get_int("pedal_low", 0, 0, 100);
    C.pedal_high = get_int("pedal_high", 60, 0, 100);
    C.pedal_color_low = get_int("pedal_color_low", 44, 0, 63);
    C.pedal_color_high = get_int("pedal_color_high", 22, 0, 63);
    C.eff_low = get_int("eff_low", 20, 0, 200);
    C.eff_high = get_int("eff_high", 45, 0, 200);
    C.eff_color_low = get_int("eff_color_low", 22, 0, 63);
    C.eff_color_high = get_int("eff_color_high", 44, 0, 63);
    get_text("eff_unit", C.eff_unit, sizeof C.eff_unit, "auto");
    get_text("eff_source", C.eff_source, sizeof C.eff_source, "average");
    get_text("gauge_brightness", C.gauge_brightness, sizeof C.gauge_brightness, "10");
    C.gauge_dim = get_int("gauge_dim", 0, -1000000, 1000000) != 0;
    if (!strcmp(C.gauge_brightness, "auto")) { strcpy(C.gauge_brightness, "10"); C.gauge_dim = 1; }   /* the old value */
    C.brightness_fixed = get_int("brightness_fixed", 0, -1000000, 1000000) != 0;
    C.bright_min = get_int("brightness_min", alt ? 1 : 3, 0, 10);
    C.bright_max = get_int("brightness_max", 10, 0, 10);
    if (C.bright_max < C.bright_min) C.bright_max = C.bright_min;
    C.loudness_range_db = get_int("loudness_range_db", 12, 3, 40);
    C.sensitivity = get_int("sensitivity", 150, 105, 500);
    C.beat_low_hz = get_int("beat_low_hz", 40, 20, 20000);
    C.beat_high_hz = get_int("beat_high_hz", 150, C.beat_low_hz + 20, 22000);
    C.beat_avg_ms = get_int("beat_avg_ms", 1500, 200, 10000);
    C.min_beat_ms = get_int("min_beat_ms", 300, 100, 3000);
    C.flash_on_beat = get_int("flash_on_beat", alt ? 0 : -1, -1000000, 1000000);
    if (C.flash_on_beat < 0) C.flash_on_beat = mode_is("beat");
    else C.flash_on_beat = C.flash_on_beat != 0;
    C.flash_ms = get_int("flash_ms", 350, 0, 2000);
    C.beat_step = get_int("beat_step", 5, 1, 32);
    C.skip_white = get_int("skip_white", 1, -1000000, 1000000) != 0;
    C.art_colors = get_int("art_colors", 0, -1000000, 1000000) != 0;
    C.auto_lead_ms = get_int("auto_lead_ms", 40, AUTO_LEAD_MIN, AUTO_LEAD_MAX);
    C.auto_intensity = get_int("auto_intensity", AUTO_BALANCED, AUTO_SUBTLE, AUTO_LIVELY);
    C.auto_drive_calm = get_int("auto_drive_calm", 1, -1000000, 1000000) != 0;
    C.players_art = get_int("players_art", 0, -1000000, 1000000) == 1;    /* on NEMESIS; HMG-API keeps its own */
    get_text("lamp_test", s, sizeof s, "off");
    long long until = 0;
    if (C.fast_changes && !strncmp(s, "timing ", 7) && (until = atoll(s + 7)) > 0) { snprintf(C.lamp_test, sizeof C.lamp_test, "%s", s); C.test_until = until; }
    test_ran = timing_test();
    if (test_ran && !is_auto()) snprintf(C.mode, sizeof C.mode, "auto");    /* the test shows Auto's beats, whatever the mode */
    C.art_max_colors = get_int("art_max_colors", 5, 1, ART_MAXC);
    C.art_vivid = get_int("art_vivid", 50, 0, 100);
    get_text("art_dir", C.art_dir, sizeof C.art_dir, "/data/data/" APP_ID "/files/nowplaying");
    C.pulse_decay = get_int("pulse_decay", 60, 0, 99);
    C.pulse_color = get_int("pulse_color", -1, -2, 63);
    C.pulse_set_car = get_int("pulse_set_car", 0, -1000000, 1000000) != 0;
    C.effect_color1 = get_int("effect_color1", 48, 0, 63);
    C.effect_color2 = get_int("effect_color2", -1, -1, 63);
    C.effect_speed = get_int("effect_speed", 1, 0, 2);
    C.switch_margin = get_int("switch_margin", 30, 0, 500);
    C.band_smoothing_ms = get_int("band_smoothing_ms", alt ? 128 : 120, 0, 3000);
    get_text("brightness_curve", C.brightness_curve, sizeof C.brightness_curve, alt ? "repo" : "range");
    get_text("bands", C.bands_text, sizeof C.bands_text, alt ? ALT_BANDS : FACTORY_BANDS);
    C.silence_db = get_int("silence_db", alt ? -70 : -55, -90, -10);
    C.idle_seconds = get_int("idle_seconds", 10, 1, 60);
    if (!C.fast_changes) C.idle_seconds = CALM_IDLE_S;
    C.override_drive_mode = get_int("override_drive_mode", 1, -1000000, 1000000) != 0;
    C.card = get_int("card", 0, -1000000, 1000000);
    C.device = get_int("device", 2, -1000000, 1000000);
    get_text("loopback_control", C.loopback_control, sizeof C.loopback_control, "Device2 Tx to Rx Internal Loopback Mode");
    get_text("light_service", C.light_service, sizeof C.light_service, "com.hkmc.micom.system");

    C.nbands = parse_bands(C.bands_text, C.band);
    if (!C.nbands) { snprintf(C.bands_text, sizeof C.bands_text, "%s", FACTORY_BANDS); C.nbands = parse_bands(C.bands_text, C.band); }

    /* Frequencies and Beat at one level: the gauge's brightness, no flashes; the colour still follows the music */
    if (C.brightness_fixed && (mode_is("spectrum") || mode_is("beat"))) {
        int lv = strcmp(C.gauge_brightness, "own") ? clampi(atoi(C.gauge_brightness), 1, 10) : 10;
        C.bright_min = C.bright_max = lv;
        C.flash_on_beat = 0;
    } else C.brightness_fixed = 0;
    C.auto_swing = C.fast_changes ? swing_of(C.bright_max, C.bright_min) : AUTO_STEADY;
    if (is_auto()) C.bright_min = swing_low(C.bright_max, C.auto_swing);
    if (mode_is("auto")) C.art_colors = 1;
    if (effect_mode() || christmas()) C.art_colors = 0;
    wheel_use(wheel_pick());
}

/* one setting outside Config (hidden ones the main loop reads itself) */
int setting_int(const char *dir, const char *key, int def, int lo, int hi) {
    const char *keep = cur_dir;
    cur_dir = dir;
    int v = get_int(key, def, lo, hi);
    cur_dir = keep;
    return v;
}

const char *settings_folder(const char *app_dir, const char *fallback) {
    struct stat st;
    return (!fallback || (!stat(app_dir, &st) && S_ISDIR(st.st_mode))) ? app_dir : fallback;
}

static long long mtime_ns(const struct stat *st) {
#ifdef __APPLE__
    return (long long)st->st_mtimespec.tv_sec * 1000000000LL + st->st_mtimespec.tv_nsec;
#else
    return (long long)st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
#endif
}

/* the newest change in the folder, to the nanosecond: the app can change two settings within one second */
int settings_changed(const char *dir) {
    static long long seen = -1;
    static char seen_dir[200];
    struct stat st;
    long long newest = stat(dir, &st) ? 0 : mtime_ns(&st);
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char p[400];
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            if (!stat(p, &st) && mtime_ns(&st) > newest) newest = mtime_ns(&st);
        }
        closedir(d);
    }
    int changed = seen >= 0 && (newest != seen || strcmp(dir, seen_dir));
    if (test_ran && !timing_test()) { test_ran = 0; changed = 1; }
    seen = newest;
    snprintf(seen_dir, sizeof seen_dir, "%s", dir);
    return changed;
}

/* ---------- the summary in the log ---------- */
static const char *swing_name(int s) { return s == AUTO_STEADY ? "steady" : s == AUTO_SMALL ? "small" : s == AUTO_MEDIUM ? "medium" : "large"; }

void settings_log(void) {
    say("settings: wheel %s (palette setting %s), defaults %s, loudness curve %s", active_palette, C.palette, C.preset, C.brightness_curve);
    say("settings: mode %s; levels %d to %d over +/-%d dB; beats %d-%d Hz above %d%% of a %d ms average, %d ms apart, flash %s for %d ms, "
        "%d wheel steps a beat; pulse keeps %d%%; bands switch at +%d%%, smoothed %d ms, \"%s\"; commands %d ms apart, "
        "idle after %d s, silence below %d dB, drive-mode colour %s",
        C.mode, C.bright_min, C.bright_max, C.loudness_range_db, C.beat_low_hz, C.beat_high_hz, C.sensitivity, C.beat_avg_ms,
        C.min_beat_ms, C.flash_on_beat ? "on" : "off", C.flash_ms, C.beat_step, C.pulse_decay, C.switch_margin,
        C.band_smoothing_ms, C.bands_text, C.min_interval_ms, C.idle_seconds, C.silence_db,
        C.override_drive_mode ? "switched off while driven" : "left alone");
    if (C.fast_changes) say("settings: fast light changes on: %d a second, and never more than %d in one", C.fast_rate, C.max_changes_per_s);
    else say("settings: fast light changes off: 120 an hour at most%s", mode_waits() ? "; this mode needs them, so the owner's light stays" : "");
    const char *su = speed_in_kmh() ? "km/h" : "mph", *eu = eff_in_km() ? "km" : "mi";
    if (night_drive())
        say("settings: Night Drive colour by speed, %d %s (#%d) to %d %s (#%d); brightness by the music",
            C.speed_low, su, C.speed_color_low, C.speed_high, su, C.speed_color_high);
    if (is_auto())
        say("settings: Auto levels %d to %d (%s changes), light %d ms %s the beat, %s, calmer while driving %s%s",
            C.bright_min, C.bright_max, swing_name(C.auto_swing), abs(C.auto_lead_ms), C.auto_lead_ms >= 0 ? "before" : "after",
            intensity_name(C.auto_intensity), C.auto_drive_calm ? "on" : "off", timing_test() ? "; timing test running" : "");
    if (christmas())
        say("settings: Christmas in red #%d, green #%d, gold #%d and snow #%d; fairy lights without music",
            christmas_colour(0), christmas_colour(1), christmas_colour(2), christmas_colour(3));
    if (C.art_colors && !gauge_mode() && !effect_mode())
        say("settings: colours from the album art, at most %d, vividness %d, file %s/art", C.art_max_colors, C.art_vivid, C.art_dir);
    if (effect_mode()) {
        static const char *sp[] = { "slow", "medium", "fast" };
        say("settings: effect %s in #%d and #%d, %s, levels %d to %d, calmer while driving %s", C.mode, C.effect_color1,
            C.effect_color2, sp[C.effect_speed], C.bright_min, C.bright_max, C.auto_drive_calm ? "on" : "off");
    }
    if (!strcmp(C.mode, "speed"))
        say("settings: speed %d %s is #%d, %d %s is #%d", C.speed_low, su, C.speed_color_low, C.speed_high, su, C.speed_color_high);
    if ((night_drive() || !strcmp(C.mode, "speed")) && C.speed_limit >= 0)
        say("settings: where the car shows a speed limit, the high end is %d %s over it", speed_over(), su);
    if (!strcmp(C.mode, "power"))
        say("settings: power %d kW is #%d, 0 kW is #%d, %d kW is #%d", C.power_low, C.power_color_low, C.power_color_zero,
            C.power_high, C.power_color_high);
    if (!strcmp(C.mode, "pedal"))
        say("settings: pedal at %d%% is #%d, at %d%% #%d, calmer while driving %s", C.pedal_low, C.pedal_color_low, C.pedal_high,
            C.pedal_color_high, C.auto_drive_calm ? "on" : "off");
    if (!strcmp(C.mode, "efficiency"))
        say("settings: efficiency (%s) %.1f %s/kWh is #%d, %.1f is #%d", C.eff_source, C.eff_low / 10.0, eu, C.eff_color_low,
            C.eff_high / 10.0, C.eff_color_high);
}
