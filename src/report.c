/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The app's Report a problem page talks to the daemon through files in its diag/ folder (beside the settings folder):
 * it writes `request` ("test", or "save colour=yes bright=no"); the daemon deletes it once read and writes `result`
 * (stage=..., then key=value lines, replaced whole after each step). The lamp test shows red, green, blue and three
 * levels, 2 s each, reading the lamp back after each. When the lamp refuses all three, it shows them again from the
 * other make's wheel. The report adds what the owner saw, and what a fault on a car nobody here has seen is found with:
 * the car's readings, its sound links, the settings, the mods, HMG-API's lines about Ambient+, the app's last crash and
 * the end of the log. All of it is gathered here; the owner is only asked what they saw.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

char diag_dir[200];
static char result[2048];
static int test_waiting;

static void add(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void add(const char *fmt, ...) {
    char line[300];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    size_t n = strlen(result), l = strlen(line);
    if (n + l + 2 > sizeof result) return;      /* past 2 KB: cut */
    memcpy(result + n, line, l);
    result[n + l] = '\n';
    result[n + l + 1] = 0;
}

/* root writing into the app's folder: never through a link left there */
static void flush(const char *stage) {
    char tmp[300], dst[300], text[2200];
    snprintf(tmp, sizeof tmp, "%s/.result.tmp", diag_dir);
    snprintf(dst, sizeof dst, "%s/result", diag_dir);
    int n = snprintf(text, sizeof text, "stage=%s\n%s", stage, result);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) { say("the lamp test's result can't be written: %s", strerror(errno)); return; }
    fchmod(fd, 0644);
    int ok = write(fd, text, n) == n;
    close(fd);
    if (!ok || rename(tmp, dst)) { say("the lamp test's result can't be written: %s", strerror(errno)); unlink(tmp); }
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* what the car and the install are: the first lines of the QR code */
static void car_keys(void) {
    char b[256], getprop[160];
    snprintf(getprop, sizeof getprop, "%s", P.getprop);
    add("v=%s", AP_VERSION);
    first_output_line(getprop, "ro.build.product", b, sizeof b); add("product=%s", b);
    first_output_line(getprop, "ro.product.name", b, sizeof b); add("name=%s", b);
    first_output_line(getprop, "persist.sys.usmAmbientLight", b, sizeof b); add("usm=%s", b);
    char out[512];
    char *argv[] = { P.service, "call", C.light_service, "76", NULL };   /* a harmless status request */
    run_output(argv, out, sizeof out);
    const char *p = strstr(out, "Parcel(");
    if (p) add("svc=%.8s", p + 7);
    else add("svc=%s", !out[0] || strstr(out, "not exist") ? "missing" : "other");
    char path[300];
    if (P.nemesis) {
        first_output_line(P.nemesis_tool, "version", b, sizeof b);
        add("nem=%s", b);
        snprintf(path, sizeof path, "%s", P.packages);
    } else {
        snprintf(path, sizeof path, "%s/installed.txt", P.hmgapi);
        if (read_first_line(path, b, sizeof b) || !b[0]) strcpy(b, "?");
        add("hmg=%s", strncmp(b, "version ", 8) ? b : b + 8);
        snprintf(path, sizeof path, "%s/mods", P.hmgapi);
    }
    char *names[64], mods[200] = "";
    int n = 0;
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        while (n < 64 && (e = readdir(d)))
            if (e->d_name[0] != '.' && strcmp(e->d_name, P.nemesis ? PACKAGE_ID : "ambient-plus")) names[n++] = strdup(e->d_name);
        closedir(d);
    }
    qsort(names, n, sizeof names[0], cmp_str);
    for (int i = 0; i < n; i++) {
        size_t l = strlen(mods);
        snprintf(mods + l, sizeof mods - l, "%s%s", i ? "," : "", names[i]);
        free(names[i]);
    }
    add("mods=%s", mods);
    add("mode=%s", C.mode);
    add("enabled=%d", C.enabled ? 1 : 0);
    add("range=%d-%d", C.bright_min, C.bright_max);
    int lp = loopback_get(C.card, C.loopback_control);
    add("loop=%s", lp > 0 ? "on" : lp == 0 ? "off" : "none");
    add("rate=%d", music_rate(C.card, C.device));
    add("songs=%ld", stats.sessions);
    if (stats.peak_db > -199) add("peak=%ld", lround(stats.peak_db));
    else add("peak=none");
    add("silence=%d", C.silence_db);
    add("sent=%ld/%ld", stats.colours, stats.brights);
    add("fast=%s all=%ld", C.fast_changes ? "on" : "off", stats.sent);     /* fast light changes; every command since the service started */
    add("chk=%ld/%ld/%ld/%ld", stats.chk[0], stats.chk[1], stats.chk[2], stats.chk[3]);
}

/* what the car answers now: the readings behind the driving modes, and where sound is playing. A reading that isn't there
   says what came instead. The motor values are getHEVStatus's flags, "-" for none; pace is the most their totals
   changed in a second since the service started, of how many looks: how fast Power can be in this car. */
static void car_readings(void) {
    static const int flags[] = { 44, 12, 1, 2, 71, 72, 89, 90, 66 };
    char b[128], ev[200] = "";
    double kmh;
    int asked = vehicle_read("speed", b, sizeof b);
    b[strcspn(b, "\r\n")] = 0;
    if (asked && parse_speed_reply(b, &kmh)) add("speed=%.0f", kmh);
    else add("speed=none (%.60s)", asked ? b : "no answer");
    asked = vehicle_read("gear.park", b, sizeof b);
    b[strcspn(b, "\r\n")] = 0;
    int park = asked ? parse_park_reply(b) : -1;
    if (park >= 0) add("park=%s", park ? "yes" : "no");
    else add("park=none (%.60s)", asked ? b : "no answer");
    double pct;
    int foot = read_pedal(&pct);
    pedal_told(b, sizeof b);
    add("pedal=%s%s", b, foot || !strcmp(b, "none") ? "" : " (not used now)");
    asked = car_link_ask("speed.sign", b, sizeof b);        /* the car's speed-limit sign, and the frame that says so */
    b[strcspn(b, "\r\n")] = 0;
    add("limit=%.100s", asked && !strncmp(b, "speed.sign ", 11) ? b + 11 : "none (no answer)");
    int got = 0, n = sizeof flags / sizeof flags[0];
    for (int i = 0; i < n; i++) {
        int v, ok = hev_get(flags[i], &v);
        size_t l = strlen(ev);
        got += ok;
        if (ok) snprintf(ev + l, sizeof ev - l, " %d:%d", flags[i], v);
        else snprintf(ev + l, sizeof ev - l, " %d:-", flags[i]);
    }
    add("ev=%d/%d", got, n);
    add("evs=%s", ev + 1);
    int changes, reads;
    power_pace(&changes, &reads);
    add("pace=%d/%d", changes, reads);
    int links = sound_links(b, sizeof b);
    add("play=%s", b[0] ? b : "none");
    add("links=%d", links);
    add("listen=%d:%d", C.card, C.device);
    if (au.sound_frames > 0) add("tempo=%.0f lock %.2f", auto_bpm(&au), au.lock);
    else add("tempo=none");
}

static void hold(void) {
    for (int w = 0; w < P.hold_ms && !stop_flag; w += 100) sleep_ms(P.hold_ms - w < 100 ? P.hold_ms - w : 100);
}

static int rgb_is(const LampStatus *s, int r, int g, int b) {
    return s->v[0] * 256 + s->v[1] == r && s->v[2] * 256 + s->v[3] == g && s->v[4] * 256 + s->v[5] == b;
}

static const char *const cname[3] = { "red", "green", "blue" };

/* red, green and blue from the wheel in use: how many the lamp took, and the lower light of a car with two */
static int show_colours(int *answered, int *dm, int *low) {
    static const int colours[3] = { 22, 44, 0 };
    int took = 0;
    LampStatus s;
    for (int i = 0; i < 3 && !stop_flag; i++) {
        int w = colours[i];
        flush(cname[i]);
        light_rgb(WR[w], WG[w], WB[w], 1);
        hold();
        Lower l;
        if (lower_is_ours() && lower_read(&l)) {
            if (l.r == WR[w] && l.g == WG[w] && l.b == WB[w]) ++*low;
            else say("lamp test: sent %d %d %d, the lower light reports %d %d %d", WR[w], WG[w], WB[w], l.r, l.g, l.b);
        }
        if (!lamp_read(&s)) continue;
        ++*answered;
        *dm = s.v[8];
        if (rgb_is(&s, WR[w], WG[w], WB[w])) took++;
        else say("lamp test: sent %d %d %d, the lamp reports %d %d %d", WR[w], WG[w], WB[w], s.v[0] * 256 + s.v[1],
                 s.v[2] * 256 + s.v[3], s.v[4] * 256 + s.v[5]);
    }
    return took;
}

void lamp_test_run(void) {
    test_waiting = 0;
    say("lamp test starting");
    wait_pending();
    check_cancel();
    result[0] = 0;
    car_keys();
    flush("start");
    car_readings();
    flush("start");
    LampStatus s;
    lamp_status_last(&s);           /* what's in the log already doesn't count as an answer */
    int reply = lamp_read(&s);
    add("reply=%d", reply);
    int dim = reply ? s.v[7] : -1;
    base.valid = 0;
    snapshot_base();
    if (base.valid) add("user=%d,%d,%d,%d,%d", base.r, base.g, base.b, base.bright, base.drive);
    else add("user=unknown");
    add("low=%s", lower_heard()[0] ? lower_heard() : "?");      /* mode, colours, speed, r g b and the calls' numbers; "0 0": one light */
    add("dim=%d", dim);
    flush("start");
    take_over_lamp(0);              /* the test is the check */

    int answered = 0, dm = -1, low = 0, cok = show_colours(&answered, &dm, &low), two = lower_is_ours();
    add("wheel=%s", active_palette);
    add("c=%d/3", cok);
    if (two) add("lc=%d/3", low);
    add("dm=%d", answered ? dm : -1);
    if (answered == 3 && !cok && !stop_flag) {      /* it answers, yet takes none of them: the other make's, then */
        int hyundai = !strcmp(active_palette, "hyundai"), again = 0, low2 = 0;
        wheel_use(!hyundai);
        int took = show_colours(&again, &dm, &low2);
        add("wheel2=%s", active_palette);
        add("c2=%d/3", took);
        say("lamp test: the %s wheel's colours, %d/3", active_palette, took);
        wheel_use(hyundai);
    }
    static const int raws[3] = { 2, 11, 6 };
    static const char *lname[3] = { "low", "high", "mid" };
    int bok = 0;
    for (int i = 0; i < 3 && !stop_flag; i++) {
        flush(lname[i]);
        light_bright_raw(raws[i], 1);
        hold();
        if (lamp_read(&s)) {
            if (s.v[6] == raws[i]) bok++;
            else say("lamp test: sent level %d, the lamp reports %d", raws[i], s.v[6]);
        }
    }
    add("b=%d/3", bok);
    flush("restoring");
    int known = base.valid, restored = 0;
    if (known) {
        restore_base();
        sleep_ms(P.hold_ms < 500 ? P.hold_ms : 500);
        restored = lamp_read(&s) && s.v[6] == base.bright && (base.drive == 2 ? s.v[8] == 2 : rgb_is(&s, base.r, base.g, base.b));
    }
    add("restored=%d", restored);
    base.valid = 0;
    forget_sent();
    say("lamp test: %s, colours %d/3, brightness %d/3, owner's light %s", reply ? "the lamp answers" : "no answer from the lamp",
        cok, bok, restored ? "back" : "not confirmed back");
    flush("done");
}

static const char *answer(const char *req, const char *key) {
    const char *p = strstr(req, key);
    if (!p) return "unknown";
    p += strlen(key);
    if (!strncmp(p, "yes", 3) && (!p[3] || p[3] == ' ' || p[3] == '\n')) return "yes";
    if (!strncmp(p, "no", 2) && (!p[2] || p[2] == ' ' || p[2] == '\n')) return "no";
    return "unknown";
}

/* a file the app wrote, as text: never through a link, and no control characters */
static int copy_app_text(FILE *f, const char *path, int one_line) {
    char b[4096];
    int h = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (h < 0) return -1;
    ssize_t n = read(h, b, one_line ? 260 : sizeof b);
    close(h);
    if (one_line) for (ssize_t i = 0; i < n; i++) if (b[i] == '\n') n = i;
    char last = one_line ? 0 : '\n';
    for (ssize_t i = 0; i < n; i++) if (b[i] == '\n' || b[i] == '\t' || (unsigned char)b[i] >= 32) fputc(last = b[i], f);
    if (last != '\n') fputc('\n', f);
    return 0;
}

/* every setting as it stands: a file each, named in small letters */
static void copy_settings(FILE *f) {
    const char *dir = settings_in_use();
    char *names[128];
    int n = 0;
    DIR *d = dir ? opendir(dir) : NULL;
    if (!d) { fputs("(none)\n", f); return; }
    struct dirent *e;
    while (n < 128 && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l && l < 40 && strspn(e->d_name, "abcdefghijklmnopqrstuvwxyz0123456789_") == l) names[n++] = strdup(e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof names[0], cmp_str);
    for (int i = 0; i < n; i++) {
        char path[300];
        snprintf(path, sizeof path, "%s/%s", dir, names[i]);
        fprintf(f, "%s=", names[i]);
        if (copy_app_text(f, path, 1)) fputs("?\n", f);
        free(names[i]);
    }
}

/* the version in a mod's mod.json, or in a NEMESIS package's NEMESIS.data */
static void mod_version(const char *dir, char *out, int len) {
    char path[400], b[8192];
    snprintf(path, sizeof path, "%s/%s", dir, P.nemesis ? "NEMESIS.data" : "mod.json");
    snprintf(out, len, "?");
    FILE *f = fopen(path, "r");
    if (!f) return;
    b[fread(b, 1, sizeof b - 1, f)] = 0;
    fclose(f);
    const char *key = P.nemesis ? "package-version" : "\"version\"", *p = strstr(b, key);
    if (!p) return;
    p += strlen(key);
    p += strspn(p, " \t\r\n:=\"");
    int n = (int)strcspn(p, "\"\r\n,");
    if (n > 0 && n < 40) snprintf(out, len, "%.*s", n, p);
}

static void copy_mods(FILE *f) {
    char dir[300];
    if (P.nemesis) snprintf(dir, sizeof dir, "%s", P.packages);
    else snprintf(dir, sizeof dir, "%s/mods", P.hmgapi);
    char *names[64];
    int n = 0;
    DIR *d = opendir(dir);
    if (!d) { fputs("(none)\n", f); return; }
    struct dirent *e;
    while (n < 64 && (e = readdir(d))) if (e->d_name[0] != '.') names[n++] = strdup(e->d_name);
    closedir(d);
    qsort(names, n, sizeof names[0], cmp_str);
    for (int i = 0; i < n; i++) {
        char one[600], v[48];
        snprintf(one, sizeof one, "%s/%s", dir, names[i]);
        mod_version(one, v, sizeof v);
        fprintf(f, "%s %s\n", names[i], v);
        free(names[i]);
    }
}

/* the hooks run inside the car's CarPlay and Android Auto apps, so what they say is in HMG-API's log, not in ours */
static void copy_hook_log(FILE *f) {
    char path[300];
    snprintf(path, sizeof path, "%s/logs/hmgapi/log.log.1", P.hmgapi);
    int old = file_tail(f, path, 60, "[ambient-plus]");
    path[strlen(path) - 2] = 0;
    int now = file_tail(f, path, 100, "[ambient-plus]");
    if (old <= 0 && now <= 0) fputs(old < 0 && now < 0 ? "(no log)\n" : "(nothing about Ambient+)\n", f);
}

static int write_report(const char *path, const char *head, int mode) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    fchmod(fd, mode);
    FILE *f = fdopen(fd, "w");
    if (!f) { close(fd); return -1; }
    char p[300];
    fputs(head, f);
    fputs("\n--- settings ---\n", f);
    copy_settings(f);
    fputs("\n--- sound ---\n", f);
    loopback_list(C.card, f);
    fputs(P.nemesis ? "\n--- packages ---\n" : "\n--- mods ---\n", f);
    copy_mods(f);
    fputs("\n--- the app's last crash ---\n", f);
    snprintf(p, sizeof p, "%s/crash", diag_dir);
    if (copy_app_text(f, p, 0)) fputs("(none)\n", f);
    if (P.nemesis) {        /* what the app's PhoneArt noted */
        fputs("\n--- covers ---\n", f);
        snprintf(p, sizeof p, "%s/heard", C.art_dir);
        copy_app_text(f, p, 0);
    } else {
        fputs("\n--- HMG-API's log, the lines about Ambient+ ---\n", f);
        copy_hook_log(f);
    }
    fputs("\n--- log ---\n", f);
    log_copy_tail(f, 400);
    int ok = !fflush(f) && !fsync(fd);
    return fclose(f) || !ok ? -1 : 0;
}

/* a USB stick: a folder on another device than the one it's in (an empty mount point is on the same one) */
static int is_stick(const char *root) {
    struct stat a, b;
    char parent[128];
    if (stat(root, &a) || !S_ISDIR(a.st_mode)) return 0;
    if (P.usb_any_dir) return 1;
    snprintf(parent, sizeof parent, "%s/..", root);
    return !stat(parent, &b) && a.st_dev != b.st_dev;
}

static void report_save(const char *req) {
    const char *colour = answer(req, "colour="), *bright = answer(req, "bright=");
    if (!result[0]) { car_keys(); car_readings(); }     /* the service restarted since the test */
    char head[2400];
    snprintf(head, sizeof head, "Ambient+ report\nseen_colour=%s\nseen_brightness=%s\n%s", colour, bright, result);
    char path[300], usb[300] = "none";
    snprintf(path, sizeof path, "%s/report.txt", P.pub);
    mkdir_for(path);
    chmod(P.pub, 0755);
    int kept = write_report(path, head, 0644) == 0;
    for (int i = 0; i < 3; i++) {
        if (!P.usb[i][0] || !is_stick(P.usb[i])) continue;
        char dir[200], name[300], stamp[32];
        snprintf(dir, sizeof dir, "%s/Ambient+ reports", P.usb[i]);
        mkdir(dir, 0777);
        chmod(dir, 0777);
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(stamp, sizeof stamp, "%Y%m%d-%H%M", &tm);
        snprintf(name, sizeof name, "%s/ambient-plus-report-%s.txt", dir, stamp);
        if (!write_report(name, head, 0666)) {
            sync();
            snprintf(usb, sizeof usb, "%s/Ambient+ reports/ambient-plus-report-%s.txt", P.usb[i], stamp);
            break;
        }
    }
    say("report saved (the owner saw the colour: %s, the brightness: %s); USB: %s", colour, bright, usb);
    add("seen=%s/%s", colour, bright);
    add("kept=%d", kept);
    add("usb=%s", usb);
    flush("saved");
}

int diag_poll(void) {
    if (test_waiting) return 1;
    char p[300], buf[64];
    snprintf(p, sizeof p, "%s/request", diag_dir);
    int fd = open(p, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    unlink(p);
    buf[n > 0 ? n : 0] = 0;
    if (!strncmp(buf, "test", 4)) { test_waiting = 1; return 1; }
    if (!strncmp(buf, "save", 4)) report_save(buf);
    return 0;
}
