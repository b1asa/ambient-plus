/* SPDX-License-Identifier: GPL-3.0-or-later */
/* ambientd: the command line, one copy at a time, the service loop, and --analyze (the off-car test interface). */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

int art_decode_main(int argc, char **argv);

#define APP_DATA "/data/data/" APP_ID
#define APP_SETTINGS APP_DATA "/files/settings"

/* On NEMESIS a byte here wakes nap(): the signal can land on another thread, and only 0.2 s follow it */
static int wake[2] = { -1, -1 };
static void on_stop(int sig) {
    int e = errno;
    (void)sig;
    stop_flag = 1;
    if (wake[1] >= 0 && write(wake[1], "", 1) < 0) { }
    errno = e;
}

/* ---------- one copy at a time ---------- */
static int read_cmdline(pid_t pid, char *a0, int l0, char *a1, int l1) {
    char p[64], buf[512];
    snprintf(p, sizeof p, "/proc/%d/cmdline", (int)pid);
    FILE *f = fopen(p, "r");
    if (!f) return -1;
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    snprintf(a0, l0, "%s", buf);
    size_t first = strlen(buf);
    snprintf(a1, l1, "%s", first + 1 < n ? buf + first + 1 : "");
    return 0;
}

/* a running service (not one of the one-shot tools, whose first argument starts with "-") */
static int list_daemons(pid_t *out, int max) {
    DIR *d = opendir("/proc");
    if (!d) return 0;
    int n = 0;
    pid_t self = getpid();
    struct dirent *e;
    while (n < max && (e = readdir(d))) {
        char *end;
        long pid = strtol(e->d_name, &end, 10);
        if (*end || pid <= 1 || pid == self) continue;
        char a0[256], a1[256];
        if (read_cmdline((pid_t)pid, a0, sizeof a0, a1, sizeof a1)) continue;
        if (strstr(a0, "ambientd") && a1[0] && a1[0] != '-') out[n++] = (pid_t)pid;
    }
    closedir(d);
    return n;
}

static int same_binary(pid_t pid) {
    char p[64];
    struct stat a, b;
    snprintf(p, sizeof p, "/proc/%d/exe", (int)pid);
    return !stat(p, &a) && !stat("/proc/self/exe", &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}

static void stop_pids(pid_t *p, int n) {
    if (!n) return;
    for (int i = 0; i < n; i++) kill(p[i], SIGTERM);
    for (int w = 0; w < 30; w++) {
        int alive = 0;
        for (int i = 0; i < n; i++) if (!kill(p[i], 0)) alive = 1;
        if (!alive) break;
        sleep_ms(100);
    }
    for (int i = 0; i < n; i++) if (!kill(p[i], 0)) { say("pid %d didn't stop: killing it", (int)p[i]); kill(p[i], SIGKILL); }
    sleep_ms(300);
}

static int one_copy(void) {
    for (;;) {
        pid_t all[32], old[32], same = 0;
        int n = list_daemons(all, 32), k = 0;
        for (int i = 0; i < n; i++) {
            if (same_binary(all[i])) { if (!same) same = all[i]; }
            else { say("an outdated copy is running (pid %d): stopping it", (int)all[i]); old[k++] = all[i]; }
        }
        stop_pids(old, k);
        if (!same) return 0;
        say("Ambient+ is already running (pid %d): standing by", (int)same);
        while (!stop_flag && !kill(same, 0)) for (int w = 0; w < 50 && !stop_flag; w++) sleep_ms(100);
        if (stop_flag) return -1;
        say("pid %d exited: taking over", (int)same);
    }
}

/* ---------- --analyze: the dry run the reference and the tests compare ---------- */
static int analyze(const char *song, const char *dir, const char *cover) {
    g_dry = 1;
    settings_load(dir ? dir : "/nonexistent");
    if (!C.debug) C.debug = 2;
    if (cover) { C.art_colors = 1; art_decode_now(cover); }
    FILE *f = fopen(song, "rb");
    if (!f) { printf("%s: %s\n", song, strerror(errno)); return 1; }
    const int rate = 48000;
    static Ana a;
    Drv d;
    ana_init(&a, rate);
    drv_reset(&d);
    rate_reset();
    auto_start(rate);
    settings_log();
    short buf[FRAMES * 2];
    long long frames = 0;
    long beats = 0;
    size_t got;
    while ((got = fread(buf, 4, FRAMES, f)) == FRAMES) {
        long long t = frames * 1000 / rate;
        Frame fr = ana_block(&a, buf, FRAMES, t);
        if (fr.beat) { beats++; if (C.debug >= 1) say("t=%6lld ms BEAT ratio=%.2f", t, fr.ratio); }
        debug_meter(&a, fr, t);
        dry_t = t;
        drive_music(&d, &a, fr, t);
        frames += FRAMES;
    }
    frames += (long long)got;
    fclose(f);
    say("analyzed %lld ms, %ld beats", frames * 1000 / rate, beats);
    return 0;
}

/* ---------- the service ---------- */
/* what a song can take mid-way without starting the beat over: timing, intensity, calmer while driving, brightness and
   brightness changes, the timing test. Anything else means a fresh start. */
static int only_live_changes(const Config *old) {
    Config x = *old;
    x.players_art = C.players_art;
    x.fast_changes = C.fast_changes; x.fast_rate = C.fast_rate; x.idle_seconds = C.idle_seconds;
    x.auto_lead_ms = C.auto_lead_ms; x.auto_intensity = C.auto_intensity; x.auto_drive_calm = C.auto_drive_calm;
    x.bright_min = C.bright_min; x.bright_max = C.bright_max; x.auto_swing = C.auto_swing;
    memcpy(x.lamp_test, C.lamp_test, sizeof x.lamp_test);
    x.test_until = C.test_until;
    return !memcmp(&x, &C, sizeof x);
}

static int timing_on(const Config *c) {
    long long now = (long long)time(NULL);
    return c->lamp_test[0] && c->test_until > now && c->test_until - now <= 600;
}

static int loop_on;
static void loopback(int on, const char *why) {
    if (loop_on == on) return;
    if (!on && why) say("%s", why);
    loopback_set(C.card, C.loopback_control, on);
    loop_on = on;
}

static const char *app_dir, *fallback_dir;
static const char *dir_now(void) { return settings_folder(app_dir, fallback_dir); }

/* a wait that keeps the app's meters going */
static void nap(int ms) {
    while (ms > 0 && !stop_flag) {
        meter_tend();
        int k = ms > 200 ? 200 : ms;
        struct pollfd pf = { wake[0], POLLIN, 0 };
        if (wake[0] >= 0) poll(&pf, 1, k);
        else sleep_ms(k);
        ms -= k;
    }
}

/* While no music plays, Christmas shows its fairy lights and the timing test flashes by itself (effect_step). The lamp
   stays ours: it passes from them to the music and back without the owner's colour flashing up in between. fairy_end
   gives it back for good. */
static int fairy;
static int idle_show(void) { return christmas() || timing_test(); }

static void fairy_take(void) {      /* from the music: the lamp is ours already */
    fairy = 1;
    effect_forget();
    say(timing_test() ? "no music: the timing test flashes twice a second" : "no music: fairy lights");
}

static void fairy_end(void) {
    if (fairy) restore_base();
    fairy = 0;
}

/* The music's light carries on from one song to the next: what listens, what the lamp was sent and their clock are kept
   while the light is held (hold_step), up to idle_seconds after the last sound. */
static Ana ana;
static Drv drv;
static int ear_rate;                /* the rate ana and Auto are set up for */
static long long ear_t0, sound_at;  /* now_ms() at t = 0, and at the last block with sound in it */
static double heard_to;             /* now_ms() up to which blocks have been heard or fed */

static void ear_start(int rate) {
    ana_init(&ana, rate);
    auto_start(rate);
    ear_rate = rate;
}

/* time to stop holding the light; Christmas's fairy lights and the timing test's flashes needn't wait as long */
static int quiet_too_long(void) {
    long long wait = C.idle_seconds * 1000LL;
    if (christmas() && C.fast_changes && wait > 3000) wait = 3000;
    if (timing_test()) wait = 1500;
    return now_ms() - sound_at >= wait;
}

static void music_over(int *driving, const char *why) {
    *driving = 0;
    if (C.enabled && !stop_flag && idle_show()) { fairy_take(); return; }
    restore_base();
    say("%s: the lights are back to normal", why);
}

/* the settings changed while the music has the lamp, or is about to; 1: another kind of mode, or switched off */
static int music_settings(int rate, int driving) {
    Config old = C;
    settings_load(dir_now());
    say("settings changed");
    settings_log();
    if (!C.enabled || mode_waits() || gauge_mode() || effect_mode()) return 1;
    if (!idle_show()) fairy_end();
    if (is_auto() && only_live_changes(&old)) {
        auto_live_update();
        if (timing_on(&old) != timing_test()) drv.sent_rgb = drv.sent_level = -1;
        return 0;
    }
    ear_start(rate);
    drv.sent_rgb = drv.sent_level = -1;
    if (!driving) return 0;
    music_dim();
    if (!strcmp(C.mode, "pulse")) {
        pulse_car_apply(1);
        wait_pending();
        link_sync();
        if (C.pulse_color >= 0) light_rgb(WR[C.pulse_color], WG[C.pulse_color], WB[C.pulse_color], 1);
        else if (C.pulse_color == -1) light_own_colour();
    }
    return 0;
}

static void reload(int driving) {
    settings_load(dir_now());
    say("settings changed");
    settings_log();
    if (!C.enabled || !idle_show()) fairy_end();
    pulse_car_apply(driving);
}

/* Between two songs, or in a pause, with nothing on the link: the light stays the music's. Silence is fed in at the pace
   sound would come, so the light settles as in a quiet passage and what follows counts as a new song. Takes 0.1 s. */
static void hold_step(void) {
    static const short silence[FRAMES * 2];
    double block = 1000.0 * FRAMES / ear_rate;
    for (int i = 0; i < 4 && !stop_flag; i++) {
        double now = (double)now_ms();
        if (now - heard_to > 1000 || now < heard_to) heard_to = now - block;     /* held up by something else */
        for (; heard_to + block <= now; ) {
            heard_to += block;
            long long t = (long long)heard_to - ear_t0;
            drive_music(&drv, &ana, ana_block(&ana, silence, FRAMES, t), t);
        }
        check_tick();
        sleep_ms(25);
    }
}

/* one stretch of music: from the capture opening to the stream closing, or a setting that needs another loop */
static void session(cap_t *cap, int rate, int *driving) {
    stats.sessions++;
    long c0 = stats.colours, b0 = stats.brights;
    double peak = -200;
    if (!*driving) {
        ear_t0 = sound_at = now_ms();
        drv_reset(&drv);
        rate_reset();
        ear_start(rate);
    } else if (rate != ear_rate) ear_start(rate);
    static short buf[FRAMES * 2];
    long long rate_at = -1000, set_at = -1000, sound_since = -1, zero_fix = -100000;
    int overruns = 0, stalls = 0, zeros = 0;
    char err[160];
    while (!stop_flag) {
        long long t = now_ms() - ear_t0;
        if (t - rate_at >= 80 || t < rate_at) {
            rate_at = t;
            if (music_rate(C.card, C.device) != rate) { say("playback stopped or changed rate: capture released"); break; }
        }
        if (t - set_at >= 150 || t < set_at) {
            set_at = t;
            meter_tend();
            guard_tick();
            helper_keep(0);
            if (diag_poll()) break;
            players_tick();
            art_poll();
            if (settings_changed(dir_now()) && music_settings(rate, *driving)) break;
        }
        int w = cap_wait(cap, 150);
        if (w < 0) {
            if (++overruns == 1 || overruns % 50 == 0) say("capture overrun (%d so far)", overruns);
            cap_recover(cap);
            continue;
        }
        if (w == 0) {
            if (++stalls == 1 || stalls % 20 == 0) say("capture: nothing for 150 ms (%d times)", stalls);
            if (stalls >= 20) { say("capture isn't delivering: reopening it"); break; }
            continue;
        }
        stalls = 0;
        if (cap_read(cap, buf, FRAMES, err, sizeof err)) {
            if (++overruns == 1 || overruns % 50 == 0) say("capture read failed (%d so far): %s", overruns, err);
            if (overruns > 500) { say("too many capture errors: closing it"); break; }
            cap_recover(cap);
            continue;
        }
        Frame f = ana_block(&ana, buf, FRAMES, t);
        heard_to = (double)(ear_t0 + t);
        if (f.zero) {
            if (++zeros * ana.block_ms >= 1000 && t - zero_fix >= 5000) {
                say("capture is all zeros while music plays: switching loopback on again");
                loopback_set(C.card, C.loopback_control, 1);
                zero_fix = t;
                zeros = 0;
            }
        } else zeros = 0;
        debug_meter(&ana, f, t);
        if (!fairy) meter_tick(&ana, f, t);     /* the app reads the meter as music playing */
        if (f.db > peak) peak = f.db;
        if (f.db > stats.peak_db) stats.peak_db = f.db;
        if (f.db > C.silence_db) {
            sound_at = now_ms();
            if (sound_since < 0) sound_since = t;
            /* Android's own mixer also carries short system sounds: they must last before they count. A timing test's
               clicks never last, and someone is waiting for them */
            if (!*driving && rate != 48000 && t - sound_since < SOUND_SETTLE_MS && !timing_test()) {
                if (fairy) effect_step(now_ms(), &fairy);
                continue;
            }
            if (!*driving && !fairy && !take_ok()) continue;
            if (!*driving) {
                if (fairy) {
                    fairy = 0;
                    drv.sent_rgb = drv.sent_level = -1;
                    for (int i = 0; i < 5; i++) rate_note(t);   /* what the fairy lights may have sent in the last second */
                } else {
                    if (!base.valid) snapshot_base();
                    take_over_lamp(1);
                }
                music_dim();
                *driving = 1;
                say("music started: the lights follow it (%s)", C.mode);
            }
        } else sound_since = -1;
        if (*driving) {     /* quiet blocks count too: they are how the light knows a passage, or a song, has ended */
            drive_music(&drv, &ana, f, t);
            check_tick();
            if (quiet_too_long()) music_over(driving, "the music is quiet");
        } else if (idle_show()) effect_step(now_ms(), &fairy);
    }
    if (peak > -199)
        say("song over: loudest %.1f dB (silence below %d dB), %ld colour and %ld brightness commands sent", peak, C.silence_db,
            stats.colours - c0, stats.brights - b0);
}

/* NEMESIS: nothing is touched (no lamp, no sound, no helper) after GUARD_STARTS starts that a restart of the head unit cut
   short, until the owner switches Ambient+ off and on. 1: asked to stop. */
static int rest_first(void) {
    int r, said = 0, off = 0;
    while (!stop_flag && (r = guard_start())) {
        if (!said) {
            said = 1;
            say(r > 0 ? "the head unit restarted soon after Ambient+ started, several times in a row: resting until Ambient+ is "
                        "switched off and on" : "can't write to %s: resting until it can", P.state);
        }
        guard_tell(r > 0 ? "restarts\n" : "full\n");
        if (r < 0) { for (int w = 0; w < 600 && !stop_flag; w++) sleep_ms(100); continue; }
        while (!stop_flag) {
            sleep_ms(500);
            if (!settings_changed(dir_now())) continue;
            settings_load(dir_now());
            if (!C.enabled) off = 1;
            else if (off) { say("switched on again: trying again"); guard_clear(); said = off = 0; break; }
        }
    }
    guard_tell(NULL);
    return stop_flag;
}

static int service(const char *app, const char *fallback) {
    app_dir = app;
    fallback_dir = fallback;
    char parent[200];
    snprintf(parent, sizeof parent, "%s", app);
    char *sl = strrchr(parent, '/');
    if (sl) *sl = 0;
    snprintf(diag_dir, sizeof diag_dir, "%s/diag", parent);
    settings_load(dir_now());
    settings_changed(dir_now());
    log_open();
    say("ambientd %s starting", AP_VERSION);
    settings_log();
    if (P.nemesis && !pipe(wake))
        for (int i = 0; i < 2; i++) { fcntl(wake[i], F_SETFD, FD_CLOEXEC); fcntl(wake[i], F_SETFL, O_NONBLOCK); }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (P.nemesis)      /* HMG-API's Ambient+ is a mod like any other here: the two never stop each other's service */
        while (!stop_flag && other_lamp_mod()) sleep_ms(1000);
    if (stop_flag || one_copy() || rest_first()) { say("stopped while standing by"); return 0; }
    meter_open();
    helper_keep(8000);
    change_load();
    boot_restore();
    int enabled_seen = -1;      /* -1: the light from before Ambient+ is still to be recorded */
    if (!other_lamp_mod()) { if (C.enabled) original_record(); else original_restore(); enabled_seen = C.enabled; }
    trip_scale = setting_int(dir_now(), "trip_scale", 185, 10, 1000);
    trip_load();
    pedal_load();
    energy_start();
    int driving = 0;
    char kind[16] = "", gauge_key[40] = "";
    long long loop_again = 0;
    while (!stop_flag) {
        meter_tend();
        guard_tick();
        reap();
        int held = driving && !strcmp(kind, "music");   /* the music has the lamp; else a gauge or an effect does */
        if (other_lamp_mod()) {
            if (driving) { restore_base(); driving = 0; }
            fairy_end();
            players_stop();
            loopback(0, NULL);
            enabled_seen = -1;
            nap(1000);
            continue;
        }
        if (diag_poll()) {
            if (driving) { restore_base(); driving = 0; }
            fairy_end();
            lamp_test_run();
            continue;
        }
        helper_keep(driving ? 0 : 8000);
        if (settings_changed(dir_now())) { if (held) music_settings(ear_rate, 1); else reload(driving); }
        players_tick();
        art_poll();
        if (!C.enabled || !idle_show()) fairy_end();    /* a session can have read the change itself */
        int timed = gauge_mode() || effect_mode();
        /* off, or a mode that only follows music. To an effect or a gauge the lamp passes straight on: giving the owner's
           light back and taking it again in between is 8 commands or more, and shows */
        if (driving && (!C.enabled || mode_waits() || (!held && !timed))) { restore_base(); driving = 0; }
        if (C.enabled != enabled_seen) {
            if (C.enabled) original_record();
            else original_restore();
            enabled_seen = C.enabled;
        }
        if (!C.enabled) { loopback(0, "switched off in the settings"); nap(500); continue; }
        if (mode_waits()) { loopback(0, "this mode needs fast light changes, which are off"); nap(500); continue; }
        if (effect_mode()) {
            loopback(0, NULL);
            if (strcmp(kind, "effect")) { gauge_forget(); gauge_key[0] = 0; effect_forget(); if (driving) link_sync(); }
            strcpy(kind, "effect");
            nap(effect_step(now_ms(), &driving));
            continue;
        }
        if (gauge_mode()) {
            loopback(0, NULL);
            char k[40];
            snprintf(k, sizeof k, "%s %s", C.mode, C.eff_source);
            if (strcmp(kind, "gauge") && driving) gauge_take();
            else if (strcmp(k, gauge_key)) gauge_forget();
            snprintf(gauge_key, sizeof gauge_key, "%s", k);
            strcpy(kind, "gauge");
            effect_forget();
            trip_scale = setting_int(dir_now(), "trip_scale", 185, 10, 1000);
            int ms = !strcmp(C.mode, "speed") ? 500 : !strcmp(C.mode, "power") ? energy_tick() : !strcmp(C.mode, "pedal") ? PEDAL_TICK_MS : 1000;
            long long turn = now_ms() + 250;
            do { gauge_step(&driving); nap(ms); } while (now_ms() < turn && !stop_flag);
            continue;
        }
        strcpy(kind, "music");
        if (!loop_on && now_ms() < loop_again) { nap(500); continue; }
        if (!loop_on) {
            if (loopback_set(C.card, C.loopback_control, 1)) {
                static int said;
                if (P.nemesis) {    /* it takes a service that keeps ending for broken; the other modes still work */
                    if (!said++) say("loopback can't be switched on: no music here, trying again every 10 s");
                    loop_again = now_ms() + 10000;
                    continue;
                }
                say("loopback can't be switched on: stopping");
                helper_stop(1);
                return 1;
            }
            loop_on = 1;
        }
        int rate = music_rate(C.card, C.device);
        if (driving && !rate && idle_show()) music_over(&driving, "the music stopped");
        else if (driving && !rate && C.fast_changes && voice_on_link(C.card, C.device)) music_over(&driving, "Siri or a call");
        else if (driving && quiet_too_long()) music_over(&driving, "no music");
        if (!rate) {
            if (driving) hold_step();
            else nap(idle_show() ? effect_step(now_ms(), &fairy) : 150);
            continue;
        }
        char err[160];
        cap_t *cap = cap_open(C.card, C.device, rate, err, sizeof err);
        if (!cap) { say("capture didn't open: %s", err); nap(2000); continue; }
        loopback_set(C.card, C.loopback_control, 1);    /* the driver may reset it when streams reopen */
        if (!driving && !fairy) snapshot_base();
        if (cap_start(cap)) say("capture didn't start");
        say("music detected: listening on card %d, device %d at %d Hz", C.card, C.device, rate);
        session(cap, rate, &driving);
        cap_close(cap);
        if (!stop_flag) { if (driving) hold_step(); else nap(300); }    /* a pause either way before the capture opens again */
    }
    say("stopping");
    if (P.nemesis) {    /* it signals only this process and ends it 0.2 s later: the light first, through the helper */
        if (driving) restore_base();
        driving = 0;
        fairy_end();
        original_restore();
        loopback(0, NULL);
        guard_clear();
    }
    helper_stop(1);     /* HMG-API's stop signal reached the helper too: the rest goes through service call */
    players_stop();
    art_kill();
    history_flush();
    if (driving) restore_base();
    fairy_end();
    original_restore();
    change_save();
    loopback(0, NULL);
    return 0;
}

/* ---------- command line ---------- */
static void usage(void) {
    fprintf(stderr,
            "ambientd %s: the car's ambient light follows the music, the car or a timed effect\n"
            "  ambientd SETTINGS [FALLBACK]           run the service (settings from SETTINGS, else FALLBACK)\n"
            "  ambientd --status [SETTINGS]           loopback switch, music on the link, running copies, settings\n"
            "  ambientd --log [LINES] [TEXT]          the end of the log (40 lines), only lines holding TEXT\n"
            "  ambientd --off [SETTINGS]              switch the loopback off\n"
            "  ambientd --stop-all [SETTINGS]         stop every running copy, then switch the loopback off\n"
            "  ambientd --testcall R G B [LEVEL]      send one colour (and level 0-10) to the lamp, as a check\n"
            "  ambientd --give-back                   stop, put the owner's light back, switch the loopback off\n"
            "  ambientd --keep, --put-back            copy the app's settings aside, and back (over an update on NEMESIS)\n"
            "  ambientd --analyze SONG [SETTINGS] [COVER]   dry run on raw 48 kHz stereo S16LE; logs the commands\n"
            "  ambientd --art-decode FILE WHEEL MAX VIVID SKIP   the sandboxed cover decoder (used by the service)\n",
            AP_VERSION);
}

static int status(void) {
    int lp = loopback_get(C.card, C.loopback_control);
    printf("loopback switch \"%s\": %s\n", C.loopback_control, lp > 0 ? "ON" : lp == 0 ? "off" : "not found");
    int r = music_rate(C.card, C.device);
    printf("music on device %d: %s\n", C.device, r == 48000 ? "yes, 48 kHz" : r == 44100 ? "yes, 44.1 kHz" : "no");
    char p[160], b[256] = "";
    snprintf(p, sizeof p, "/proc/asound/card%d/pcm%dc/sub0/status", C.card, C.device);
    FILE *f = fopen(p, "r");
    if (f) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
    printf("capture side (%s): %s\n", p, strstr(b, "RUNNING") ? "RUNNING (the service is listening)" : strstr(b, "PREPARED") ? "PREPARED"
                                         : strstr(b, "XRUN") ? "XRUN" : "closed");
    pid_t pids[32];
    int n = list_daemons(pids, 32);
    for (int i = 0; i < n; i++) printf("service running: pid %d\n", (int)pids[i]);
    printf("%d service process%s%s\n", n, n == 1 ? "" : "es", n > 1 ? " (more than one!)" : "");
    g_dry = 1;
    settings_log();
    return 0;
}

static int testcall(int argc, char **argv) {
    helper_stop(1);     /* straight through service call */
    light_config(9, 1, 1);      /* custom colours only show with the drive-mode colour off */
    int r = atoi(argv[2]), g = atoi(argv[3]), b = atoi(argv[4]);
    int v[3] = { r, g, b };
    char a[3][12];
    for (int i = 0; i < 3; i++) snprintf(a[i], sizeof a[i], "%d", ((v[i] >> 8) & 0xff) | ((v[i] & 0xff) << 8));
    char *cmd[] = { P.service, "call", C.light_service, "78", "i32", "2", "i32", a[0], "i32", "2", "i32", a[1], "i32", "2", "i32", a[2], NULL };
    printf("running:");
    for (int i = 0; cmd[i]; i++) printf(" %s", cmd[i]);
    printf("\n");
    fflush(stdout);
    pid_t p = spawn(cmd, 1, NULL);
    if (p > 0) waitpid(p, NULL, 0);
    if (argc > 5) light_bright_raw(atoi(argv[5]) + 1, 1);
    return 0;
}

/* Before NEMESIS removes or updates the package, its service already stopped (perhaps before it could do this itself).
   Never in the way of that: 25 s at most, and always 0. */
static void too_long(int sig) { (void)sig; _exit(0); }

static int give_back(void) {
    signal(SIGALRM, too_long);
    alarm(25);
    settings_load(APP_SETTINGS);
    log_open();
    pid_t all[32], ours[32];
    int n = list_daemons(all, 32), k = 0;
    for (int i = 0; i < n; i++) if (same_binary(all[i])) ours[k++] = all[i];
    stop_pids(ours, k);
    Owner o;
    int dirty = 0, have = !saved_load(&o, &dirty);
    if (have && o.low.valid) helper_keep(8000);     /* only the helper can find the lower light */
    else helper_stop(1);                            /* straight through service call */
    if (have && dirty) {
        base = o;
        we_set_dim = o.dim > 0;
        restore_base();
    }
    original_restore();
    helper_stop(1);
    if (!other_lamp_mod()) loopback_set(C.card, C.loopback_control, 0);     /* else that one may be listening */
    guard_clear();
    guard_tell(NULL);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--art-decode")) return art_decode_main(argc, argv);
    setvbuf(stdout, NULL, _IOLBF, 0);
    paths_default();
    if (P.nemesis) umask(022);      /* the app reads P.pub; whatever started this may have set another */
    ssize_t n = readlink("/proc/self/exe", self_exe, sizeof self_exe - 1);
    if (n > 0) self_exe[n] = 0;
    else if (!realpath(argv[0], self_exe)) self_exe[0] = 0;
    if (argc < 2) { usage(); return 2; }
    const char *a = argv[1];
    if (!strcmp(a, "--analyze") && argc >= 3) return analyze(argv[2], argc > 3 ? argv[3] : NULL, argc > 4 ? argv[4] : NULL);
    if (!strcmp(a, "--off") || !strcmp(a, "--stop-all")) {
        settings_load(argc > 2 ? argv[2] : APP_SETTINGS);
        if (!strcmp(a, "--stop-all")) {
            pid_t pids[32];
            int k = list_daemons(pids, 32);
            for (int i = 0; i < k; i++) say("stopping ambientd pid %d", (int)pids[i]);
            stop_pids(pids, k);
        }
        return loopback_set(C.card, C.loopback_control, 0) ? 1 : 0;
    }
    if (!strcmp(a, "--give-back")) return give_back();
    if (!strcmp(a, "--keep")) { log_open(); return keep_settings(APP_DATA); }
    if (!strcmp(a, "--put-back")) { log_open(); return put_back_settings(APP_DATA); }
    if (!strcmp(a, "--log")) return log_print_tail(argc > 2 ? atoi(argv[2]) : 40, argc > 3 ? argv[3] : NULL);
    if (!strcmp(a, "--status")) { settings_load(argc > 2 ? argv[2] : APP_SETTINGS); return status(); }
    if (!strcmp(a, "--testcall") && argc >= 5) { settings_load(APP_SETTINGS); return testcall(argc, argv); }
    if (a[0] == '-') { usage(); return 2; }
    return service(a, argc > 2 ? argv[2] : NULL);
}
