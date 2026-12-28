/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * ambientd: the Ambient+ service. It makes the car's ambient light follow the music, the car's speed, power or
 * efficiency, or a timed effect. This header is what the daemon's modules share:
 *   util.c      clock, the log, files, child programs
 *   settings.c  the settings folder, the colour wheels, the summary in the log
 *   lamp.c      commands to the lamp, the owner's own light (saved, checked, put back), the rate guard
 *   lower.c     the lower light of cars that have two
 *   capture_*.c the loopback switch and the capture device (tinyalsa on the car, stand-ins on the Mac)
 *   analysis.c  FFT, beats, spectrum bands, loudness
 *   art.c       album artwork colours (decoded in a sandboxed child, artimg.c)
 *   players.c   the helper that brings the cover of the head unit's own players (USB, Bluetooth, apps)
 *   car.c       speed, Park and the pedal from HMG-API, the car's speed-limit sign, the gauge colours
 *   energy.c    power, efficiency, the trip and the drive history from the car's EV service
 *   drive.c     the light in each mode: music, Auto and Night Drive, effects, gauges; the meter stream
 *   report.c    the lamp test and the problem report
 *   main.c      command line, the service loop, --analyze
 */
#ifndef AMBIENTD_H
#define AMBIENTD_H

#include <signal.h>
#include <stdio.h>
#include <sys/types.h>
#include "auto.h"
#include "artpal.h"

#ifndef AP_VERSION
#error "AP_VERSION comes from the VERSION file (the build passes -DAP_VERSION)"
#endif

#define FRAMES 512              /* frames per capture read and analysis step */
#define NFFT 2048
#define MAXBANDS 12
#define SOUND_SETTLE_MS 2000    /* Android-mixer audio must last this long before it counts */
#define KMH_PER_MPH 1.609344
#define APP_ID "lightvibes.app" /* the lamp app's Android ID: CarPlay Ultra-Lite finds the app by it */
#define HELPER_CLASS "ambientplus.app.LampBridge"
#define PACKAGE_ID "ambient.plus"       /* on NEMESIS */
#define METER_SOCKET "ambient-plus.meter"

/* ---------- settings (settings.c) ---------- */
typedef struct {
    int lo, hi;                 /* Hz */
    int idx;                    /* wheel index, or -1 for a direct #RRGGBB colour */
    int rgb;                    /* packed 0xRRGGBB */
    double boost;
} Band;

typedef struct {
    char palette[16], preset[16], mode[16], speed_unit[16], eff_unit[16], eff_source[16];
    char gauge_brightness[16], brightness_curve[16];
    int enabled, debug, min_interval_ms, max_changes_per_s, fast_changes, fast_rate;
    int speed_low, speed_high, speed_color_low, speed_color_high, speed_limit;
    int power_low, power_high, power_color_low, power_color_zero, power_color_high;
    int pedal_low, pedal_high, pedal_color_low, pedal_color_high;
    int eff_low, eff_high, eff_color_low, eff_color_high;
    int gauge_dim, brightness_fixed, bright_min, bright_max, loudness_range_db, sensitivity;
    int beat_low_hz, beat_high_hz, beat_avg_ms, min_beat_ms, flash_on_beat, flash_ms, beat_step, skip_white;
    int art_colors, auto_lead_ms, auto_intensity, auto_drive_calm, auto_swing, players_art;
    char lamp_test[32]; long long test_until;
    int art_max_colors, art_vivid; char art_dir[160];
    int pulse_decay, pulse_color, pulse_set_car, effect_color1, effect_color2, effect_speed;
    int switch_margin, band_smoothing_ms, silence_db, idle_seconds, override_drive_mode, card, device;
    char bands_text[256]; int nbands; Band band[MAXBANDS];
    char loopback_control[96], light_service[64];
} Config;

extern Config C;
extern int g_dry;                       /* --analyze: nothing reaches the lamp; commands are logged as DRY lines */
extern const unsigned char *WR, *WG, *WB;   /* the active 64-colour wheel */
extern unsigned char pale_tab[64];      /* its pale (pastel and white) stretch */
extern char active_palette[16];         /* "kia" or "hyundai" */
extern const double SWING_SHARE[4];

void settings_load(const char *dir);
const char *settings_folder(const char *app_dir, const char *fallback);
int settings_changed(const char *dir);
void settings_log(void);
const char *settings_in_use(void);      /* the folder they were read from */
int setting_int(const char *dir, const char *key, int def, int lo, int hi);
int wheel_pick(void);                   /* from the setting, or detected; returns 1 for Hyundai */
void wheel_use(int hyundai);
void wheel_from_owner(int r, int g, int b);
int wheel_has(int hyundai, int r, int g, int b);
int wheel_pale(int i);
int wheel_next(int i, int step);
int wheel_rgb(int i);
int christmas_colour(int k);            /* the active wheel's red, green, gold and snow (k 0 to 3) */
int swing_of(int max, int min);
int swing_low(int max, int swing);
int effect_mode(void), gauge_mode(void), is_auto(void), night_drive(void), christmas(void), pulse_drive_colour(void);
int timing_test(void);
int mode_waits(void);                   /* the mode needs fast light changes, and they're off */
int paced(void);                        /* fast light changes, at so few a second that each one is picked */
const char *intensity_name(int i);

/* ---------- outside paths and waits: fixed on the car, moved by the tests ---------- */
typedef struct {
    char service[128], logcat[128], getprop[128], app_process[128];
    int nemesis;                /* run by NEMESIS, without HMG-API (nemesis.c) */
    char hmgapi[128];           /* HMG-API's data folder: installed.txt, mods/, settings/hmgapi.json */
    char packages[128];         /* NEMESIS's packages, a folder each */
    char nemesis_tool[128];
    char build_prop[128];
    char state[160];            /* ours, private: the log, the saved light, the trip, the energy log */
    char pub[160];              /* ours, readable by the app and adb: blocked, user_color, art_state, units, report */
    char boot_id[128];
    char asound[128];           /* the kernel's list of sound links */
    char usb[3][64];
    char apk[200];              /* the app (the lamp helper lives in it); empty: found from the binary's folder */
    int read_wait_ms;           /* after asking the lamp for its status, before reading the reply */
    int hold_ms;                /* the lamp test: how long each step shows */
    int boot_retry_ms;          /* restore at boot: between tries */
    int check_ms;               /* the lamp check: after taking the lamp over, before reading it back */
    int well_ms;                /* NEMESIS: run this long, the service counts as well started */
    long long room_low;         /* tests: bytes free on /data that count as nearly full */
    long long (*clock)(void);   /* for the other-mod check's 3 s cache */
    int usb_any_dir;            /* tests: any folder under a USB root counts as a stick */
    char meter[100];            /* tests: the app's meter socket as a file; empty: the abstract METER_SOCKET */
} Paths;
extern Paths P;
void paths_default(void);

/* ---------- util.c ---------- */
extern volatile sig_atomic_t stop_flag;
extern char self_exe[256];
long long now_ms(void);
void sleep_ms(int ms);
void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int log_open(void);
void log_close(void);
int log_print_tail(int lines, const char *filter);
void log_copy_tail(FILE *out, int lines);
int file_tail(FILE *out, const char *path, int lines, const char *filter);     /* lines written, or -1: no such file */
void mkdir_for(const char *path);       /* the folder a file goes in, and its parents (0755) */
int write_atomic(const char *path, const char *text, int mode, int durable);
int read_first_line(const char *path, char *buf, int len);
pid_t spawn(char *const argv[], int out_fd, char *const envp[]);
int run_output(char *const argv[], char *out, int len);    /* exit status, or -1; out holds what it printed */
int first_output_line(const char *prog, const char *arg, char *out, int len);

/* ---------- lamp.c ---------- */
typedef struct { int valid, colours, speed, r, g, b; } Lower;       /* the lower light, as the owner has it (lower.c) */
typedef struct { int valid, r, g, b, bright, drive, dim; Lower low; } Owner;    /* dim: 1 off, 2 dimmed in the dark, -1 unknown */
typedef struct { int found, fresh; int v[9]; } LampStatus;
typedef struct { long colours, brights, sessions; double peak_db; long chk[4]; long sent; } LampStats;      /* sent: every command */
extern Owner base;
extern LampStats stats;
extern pid_t pending_pid;
extern int we_set_dim, we_set_link, pulse_applied;
extern long long dry_t;
void reap(void);
void wait_pending(void);
int helper_ask(const char *line, int confirm, const char *key, char *out, int len);
void call_service(char **argv, int confirm);
void light_rgb(int r, int g, int b, int confirm);
void light_own_colour(void);            /* the owner's colour, on both lights, while the brightness is ours */
void light_config(int mode, int data, int confirm);
void light_bright_raw(int raw, int confirm);
void lamp_tell(void);
void helper_stop(int for_good);
pid_t app_class_start(const char *cls, const char *arg, int *to, int *from, int *ask, int *answer);     /* ask: NEMESIS */
void helper_keep(int wait_ms);
int lamp_status_last(LampStatus *s);
int lamp_read(LampStatus *s);
int saved_load(Owner *o, int *dirty);
void saved_write(const Owner *o, int dirty);
void snapshot_base(void);
void take_over_lamp(int with_check);
int apply_light(const Owner *o);
void restore_base(void);
void link_sync(void);
void music_dim(void);
void gauge_dim_apply(void);
void check_tick(void);
void check_cancel(void);
void forget_sent(void);
void original_record(void);
void original_restore(void);
void pulse_car_apply(int active);
int other_lamp_mod(void);
void boot_restore(void);
int rate_ok(long long t, int beat);
void rate_note(long long t);
void rate_reset(void);
double change_room(void);               /* how many changes may go out right now */
int change_ok(int spare);
void change_note(void);
int take_ok(void);
int change_wait(void);
void change_load(void);
void change_save(void);

/* ---------- lower.c ---------- */
int lower_read(Lower *o);
void lower_follow(int r, int g, int b, int confirm);
void lower_tick(long long t, int late);
int lower_give_back(const Owner *o);
int lower_done(const Owner *o);
int lower_is_ours(void);
const char *lower_heard(void);

/* ---------- capture (capture_alsa.c on the car, capture_host.c for the Mac build) ---------- */
typedef struct cap cap_t;
int loopback_set(int card, const char *name, int on);   /* 0 done (logged), -1 refused or failed */
int loopback_get(int card, const char *name);           /* 1 on, 0 off, -1 no such switch */
void loopback_list(int card, FILE *out);                /* every loopback control the card has, for the report */
cap_t *cap_open(int card, int device, int rate, char *err, int errlen);
int cap_start(cap_t *c);
int cap_wait(cap_t *c, int ms);                         /* 1 data, 0 timeout, < 0 overrun */
int cap_read(cap_t *c, short *buf, int frames, char *err, int errlen);   /* 0 ok */
void cap_recover(cap_t *c);
void cap_close(cap_t *c);
int music_rate(int card, int device);                   /* 48000 CarPlay, 44100 Android's mixer, 0 not music */
int sound_links(char *playing, int len);                /* how many playback links there are; those in use as card:device@rate */
int voice_on_link(int card, int device);                /* Siri or a call is on the link: it plays, but not at a music rate */

/* ---------- analysis.c ---------- */
typedef struct {
    int rate; double block_ms;
    float ring[NFFT]; int filled;
    float re[NFFT], im[NFFT];
    double fast, slow; long long last_beat;
    double sm[MAXBANDS], bdb[MAXBANDS]; int sel;
    double ref_db, ref16;
} Ana;
typedef struct { double db, rms, ratio; int beat, zero; } Frame;
void ana_init(Ana *a, int rate);
Frame ana_block(Ana *a, const short *pcm, int frames, long long t);
int ana_level(const Ana *a, double db);

/* ---------- art.c ---------- */
typedef struct {
    ArtPalette pal; int valid;
    int order[ART_MAXC], pos;   /* Beat: palette positions in wheel order, and where the walk is */
    char info[200];
} ArtNow;
extern ArtNow art;
extern char art_state_path[300];
int art_active(void);
void art_poll(void);
int art_decode_now(const char *path);
int art_band_colour(int band);
void art_publish_now(void);
void art_kill(void);
int art_reaped(pid_t pid, int status);

/* ---------- players.c ---------- */
void players_tick(void);
void players_stop(void);
int players_reaped(pid_t pid);

/* ---------- nemesis.c: only there (P.nemesis), but for car_link, the helper's answers about the car ---------- */
extern volatile int data_room;          /* 0: /data is nearly full, so nothing of ours grows */
int guard_start(void);                  /* 0 go on, 1 rest, -1 can't tell */
void guard_tick(void);
void guard_clear(void);
void guard_tell(const char *why);       /* for the app; NULL: nothing to tell */
void car_link_set(int wr, int rd);
int car_link_ask(const char *name, char *buf, int len);
int car_link_tell(const char *what);
void car_link_look(void);
int keep_settings(const char *app);     /* app: the app's data folder */
int put_back_settings(const char *app);

/* ---------- car.c ---------- */
extern volatile int car_unit;           /* the car's distance unit: 0 unknown, 1 km, 2 miles */
int vehicle_read(const char *name, char *buf, int len);
int parse_speed_reply(const char *b, double *kmh);
int parse_park_reply(const char *b);
int read_speed(double *kmh);
int park_state(void);
double night_speed(void);
int gauge_walk(double v, double lo, double hi, int a, int b);
int speed_in_kmh(void), eff_in_km(void);
int gauge_walk_held(double v, double lo, double hi, int a, int b, int held);
int speed_wheel_index(double kmh);
int speed_light_index(double kmh, int held);    /* what the light shows: in four steps without fast light changes */
int speed_line(char *b, int len, double kmh, int idx);  /* for the app */
int parse_limit_reply(const char *b);   /* the number on the car's speed-limit sign, 0 for none */
int speed_over(void);                   /* how far over the limit the high colour comes, in the car's unit */
void limit_tick(long long now);         /* while Speed or Night Drive has the light */
void limit_forget(void);
int limit_shown(void);                  /* the limit in use, in the car's unit; 0 for none */
void speed_range(double *lo, double *hi);   /* what the colours stretch over now, in the car's unit */
int power_wheel_index(double kw, int held);     /* held: the colour shown now, kept while the reading is close to it; or -1 */
int pedal_wheel_index(double pct, int held);
#define PEDAL_TICK_MS 100
int parse_pedal_reply(const char *b, double *raw);
int pedal_percent(double raw, long long t, double *pct);
int read_pedal(double *pct);
void pedal_load(void);
void pedal_told(char *b, int len);      /* for the report */

/* ---------- energy.c ---------- */
extern int trip_scale;
int hev_get(int flag, int *v);
void power_reset(void);
void power_add(int motor, long long t, long wh);
int power_now(long long t, double *kw);
void power_pace(int *changes, int *reads);
long regen_step(long prev, long now);
long net_step(long prev, long now);
int read_power(double *kw);
int trip_eff(double *v, int km);        /* 1 value, 0 none, -1 not ready yet (under 0.5 km) */
double avg_eff_of(int unit, int tenths, int km);
int avg_eff(double *v, int km);
void trip_load(void);
void trip_save(void);
void energy_sample(int full);
void history_tick(void);
void history_flush(void);
void history_hello(int fd);
void history_reset(void);
int energy_tick(void);                  /* ms from one reading of the motors to the next */
void energy_start(void);

/* ---------- drive.c ---------- */
typedef struct {
    int idx;                    /* wheel index now (Beat walks it) */
    int sent_rgb, sent_level;   /* last sent: packed RGB and UI level, -1 none */
    long long last_color, last_bright, flash_until;
    long long test_flash, test_beat;    /* the timing test: its last flash, and Auto's last beat */
    double pulse;
    int shown;                  /* the wheel index Auto last sent, -1 none */
    long long cover;            /* whose colours it was one of (au_key) */
    long long rise_at, fall_at; /* a paced pulse: when it rose, and when it falls (0: none under way) */
} Drv;
extern Auto au;
void drv_reset(Drv *d);
void auto_start(int rate);
void auto_live_update(void);
void drive_music(Drv *d, Ana *a, Frame f, long long t);
void auto_colours_line(char *b, int len);
int effect_step(long long t, int *active);
void effect_forget(void);
int effect_frame(const char *mode, int c1, int c2, int speed, int lo, int hi, long long t, int *idx, int *level);
int effect_period_ms(const char *mode, int speed);
int gauge_step(int *active);
double pedal_shown(double v, long long t, int calm);
void gauge_forget(void);
void gauge_take(void);
void gauge_brightness_apply(void);
void meter_open(void);
void meter_tend(void);
void meter_broadcast(const char *b, int n);
void meter_tick(const Ana *a, Frame f, long long t);
void debug_meter(const Ana *a, Frame f, long long t);

/* ---------- report.c ---------- */
extern char diag_dir[200];
int diag_poll(void);                    /* 1: a lamp test is waiting */
void lamp_test_run(void);

#endif
