/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * What the service does for itself on NEMESIS, where no HMG-API stands around it (P.nemesis; the build's -DAP_NEMESIS):
 *   - a guard at start: head units that restart soon after the service started, GUARD_STARTS times in a row, get no
 *     light from it until the owner switches Ambient+ off and on;
 *   - no growing files while /data is nearly full (it is 1 GiB there, and a full one costs every app its data);
 *   - the car's speed and Park, asked of the lamp helper, which has Android's binder, over a pipe of their own; that
 *     helper also has Android start the app's PhoneArt, which hears the covers CarPlay and Android Auto announce;
 *   - the app's settings over an update: NEMESIS removes the app first, and its settings with it.
 * It writes to P.state, P.pub and the app's own files folder, and nowhere else.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include "ambientd.h"

/* ---------- the guard at start ---------- */
#define GUARD_STARTS 3          /* starts in a row that a restart of the head unit cut short */
#define ROOM_LOOK_MS 60000
#define ROOM_LOW (32LL << 20)   /* bytes free on /data: below it nothing of ours grows */

volatile int data_room = 1;
static long long guard_since = -1, room_at = -1;

static void in_state(char *b, int len, const char *name) { snprintf(b, len, "%s/%s", P.state, name); }

static void room_look(void) {
    struct statvfs v;
    room_at = now_ms();
    if (statvfs(P.state, &v)) return;
    long long low = P.room_low ? P.room_low : ROOM_LOW;
    int now = (long long)v.f_bavail * (long long)v.f_frsize >= low;
    if (now == data_room) return;
    if (!now) say("/data is nearly full: no log and no drive history until there is room");
    data_room = now;
    if (now) say("/data has room again");
}

/* Before the lamp or the sound is touched. The file holds this boot's id and how many boots in a row have got here
   without guard_tick seeing the service run well; it is on the disk before anything else happens.
   0: go on; 1: rest (too many); -1: it can't be written, so nothing could be counted */
int guard_start(void) {
    if (!P.nemesis) return 0;
    char path[300], line[128], boot[64] = "", was[64] = "";
    int n = 0;
    in_state(path, sizeof path, "starts");
    mkdir_for(path);
    room_look();
    read_first_line(P.boot_id, boot, sizeof boot);
    for (char *c = boot; *c; c++) if (*c == ' ') *c = '_';
    if (read_first_line(path, line, sizeof line) || sscanf(line, "%63s %d", was, &n) != 2 || n < 0 || n > 1000) { n = 0; was[0] = 0; }
    if (!boot[0] || strcmp(boot, was)) n++;
    snprintf(line, sizeof line, "%s %d\n", boot[0] ? boot : "?", n);
    if (write_atomic(path, line, 0644, 1)) return -1;
    guard_since = now_ms();
    return n > GUARD_STARTS;
}

/* the service has run well for a while, or was asked to stop, or the owner said to try again: start counting afresh */
void guard_clear(void) {
    if (!P.nemesis) return;
    char path[300];
    in_state(path, sizeof path, "starts");
    unlink(path);
    guard_since = -1;
}

void guard_tick(void) {
    if (!P.nemesis) return;
    long long t = now_ms();
    if (guard_since >= 0 && t - guard_since >= P.well_ms) guard_clear();
    if (room_at < 0 || t - room_at >= ROOM_LOOK_MS || t < room_at) room_look();
}

/* for the app: why there is no light */
void guard_tell(const char *why) {
    char path[300];
    snprintf(path, sizeof path, "%s/resting", P.pub);
    if (!why) { unlink(path); return; }
    write_atomic(path, why, 0644, 0);
    chmod(P.pub, 0755);
}

/* ---------- the car's readings through the helper ----------
   "7 speed\n" is answered "7 speed 43.20\n", "7 gear.park\n" with "7 gear.park 1\n" (both asked on NEMESIS only), and
   "7 hev.71\n", a motor value, with "7 hev.71 1234\n", as is "7 speed.limit\n" with "7 speed.limit 45\n"; "-" for no value,
   "?" when it can't be read there. The number tells an answer that came too late from the one waited for. Asked from more
   than one thread. "0 covers\n" (car_link_tell) is no question: it has the app's PhoneArt started, and a line numbered 0
   says why it couldn't be. */
#define COVER_LINES 50          /* of those in the log, for one run of the service */
#define ASK_MS 1000
#define ASK_MISSES 5            /* unanswered in a row: the car's service hangs, so leave it alone for a while */
#define ASK_REST_MS 30000

static pthread_mutex_t link_lock = PTHREAD_MUTEX_INITIALIZER;
static struct { int wr, rd, len, misses; unsigned seq; long long rest_until; char buf[512]; } L = { .wr = -1, .rd = -1 };

static void link_drop(void) {
    if (L.wr >= 0) close(L.wr);
    if (L.rd >= 0) close(L.rd);
    L.wr = L.rd = -1;
    L.len = L.misses = 0;
    L.rest_until = 0;
}

/* a new helper's two pipes (-1, -1: none); this closes them */
void car_link_set(int wr, int rd) {
    pthread_mutex_lock(&link_lock);
    link_drop();
    L.wr = wr;
    L.rd = rd;
    if (wr >= 0) fcntl(wr, F_SETFL, fcntl(wr, F_GETFL) | O_NONBLOCK);
    if (rd >= 0) fcntl(rd, F_SETFL, fcntl(rd, F_GETFL) | O_NONBLOCK);
    pthread_mutex_unlock(&link_lock);
}

static int cover_line(char *line) {
    static int lines;
    if (strncmp(line, "0 ", 2)) return 0;
    for (char *c = line; *c; c++) if ((unsigned char)*c < 32 || *c == 127) *c = ' ';
    if (lines++ < COVER_LINES) say("album art: can't listen for the phone's covers: %s", line + 2);
    return 1;
}

/* the next answer, or 0 at the deadline (0: without waiting) or when the helper is gone */
static int link_line(char *line, int len, long long deadline) {
    for (;;) {
        char *nl = memchr(L.buf, '\n', L.len);
        if (nl) {
            int n = (int)(nl - L.buf);
            snprintf(line, len, "%.*s", n, L.buf);
            L.len -= n + 1;
            memmove(L.buf, nl + 1, L.len);
            if (cover_line(line)) continue;
            return 1;
        }
        if (L.len == (int)sizeof L.buf) L.len = 0;      /* no line of ours is this long */
        long long left = deadline ? deadline - now_ms() : 0;
        if (deadline && left <= 0) return 0;
        struct pollfd pf = { L.rd, POLLIN, 0 };
        int r = poll(&pf, 1, (int)left);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return 0;
        ssize_t k = read(L.rd, L.buf + L.len, sizeof L.buf - L.len);
        if (k < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (k <= 0) { link_drop(); return 0; }
        L.len += (int)k;
    }
}

int car_link_ask(const char *name, char *buf, int len) {
    int ok = 0;
    buf[0] = 0;
    pthread_mutex_lock(&link_lock);
    if (L.wr >= 0 && now_ms() >= L.rest_until) {
        char q[96], line[sizeof L.buf + 1], tag[16];
        if (!++L.seq) L.seq = 1;
        unsigned seq = L.seq;
        int ql = snprintf(q, sizeof q, "%u %s\n", seq, name), tl = snprintf(tag, sizeof tag, "%u ", seq);
        ssize_t w = write(L.wr, q, ql);
        if (w == ql) {
            long long deadline = now_ms() + ASK_MS;
            while (!ok && link_line(line, sizeof line, deadline))
                if (!strncmp(line, tag, tl)) { snprintf(buf, len, "%s\n", line + tl); ok = 1; }
        } else if (w >= 0 || (errno != EAGAIN && errno != EINTR)) link_drop();
        if (ok) L.misses = 0;
        else if (L.wr >= 0 && ++L.misses >= ASK_MISSES) { L.misses = 0; L.rest_until = now_ms() + ASK_REST_MS; }
    }
    pthread_mutex_unlock(&link_lock);
    return ok;
}

/* without waiting for anything; not 0 if it couldn't be said now */
int car_link_tell(const char *what) {
    char q[96];
    int ql = snprintf(q, sizeof q, "0 %s\n", what), r = -1;
    if (pthread_mutex_trylock(&link_lock)) return -1;
    if (L.wr >= 0 && write(L.wr, q, ql) == ql) r = 0;
    pthread_mutex_unlock(&link_lock);
    return r;
}

/* from the main loop: what came since; an answer nobody waits for any more is dropped */
void car_link_look(void) {
    char line[sizeof L.buf + 1];
    if (pthread_mutex_trylock(&link_lock)) return;
    while (L.rd >= 0 && link_line(line, sizeof line, 0)) { }
    pthread_mutex_unlock(&link_lock);
}

/* ---------- the app's settings over an update ----------
   Kept: the files of the app's files and shared_prefs folders, and of the folders right inside files, but for the covers
   and the lamp test. P.state/kept is there from the moment they are all copied until they are all back in the app, so a
   power cut in between leaves them for the next try. */
#define KEEP_FILES 300
#define KEEP_BYTES 65536        /* a settings file is a few bytes, a preset one or two KB */

static const char *const KEEP[] = { "files", "shared_prefs" };

static int copy_small(const char *from, const char *to, const struct stat *st, uid_t uid, gid_t gid) {
    static char b[KEEP_BYTES + 1];
    int fd = open(from, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, b, sizeof b);
    close(fd);
    if (n < 0 || n > KEEP_BYTES) return -1;
    char tmp[620];
    snprintf(tmp, sizeof tmp, "%s.tmp", to);
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    int ok = write(fd, b, n) == n && !fchown(fd, uid, gid) && !fchmod(fd, st->st_mode & 0777) && !fsync(fd);
    close(fd);
    if (ok && !rename(tmp, to)) return 0;
    unlink(tmp);
    return -1;
}

/* a folder as st describes it; one already there is left as it is, a link never followed */
static int folder(const char *path, const struct stat *st, uid_t uid, gid_t gid) {
    struct stat there;
    if (!mkdir(path, 0700)) return chown(path, uid, gid) || chmod(path, st->st_mode & 0777) ? -1 : 0;
    return errno == EEXIST && !lstat(path, &there) && S_ISDIR(there.st_mode) ? 0 : -1;
}

typedef struct { uid_t uid; gid_t gid; int missing_only, copied, failed, left; } Copy;

static void copy_folder(const char *from, const char *to, int deep, Copy *c) {
    DIR *d = opendir(from);
    if (!d) { c->failed++; return; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "nowplaying") || !strcmp(e->d_name, "diag")) continue;
        char a[512], b[512];
        struct stat st, there;
        if (snprintf(a, sizeof a, "%s/%s", from, e->d_name) >= (int)sizeof a || snprintf(b, sizeof b, "%s/%s", to, e->d_name) >= (int)sizeof b
            || lstat(a, &st)) { c->failed++; continue; }
        if (S_ISDIR(st.st_mode) && deep) {
            if (folder(b, &st, c->uid, c->gid)) c->failed++;
            else copy_folder(a, b, 0, c);
        } else if (S_ISREG(st.st_mode)) {
            if (c->missing_only && !lstat(b, &there)) continue;
            if (c->left-- <= 0 || copy_small(a, b, &st, c->uid, c->gid)) c->failed++;
            else c->copied++;
        }
    }
    closedir(d);
}

static void remove_folder(const char *path, int depth) {
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[512];
        struct stat st;
        if (snprintf(p, sizeof p, "%s/%s", path, e->d_name) >= (int)sizeof p || lstat(p, &st)) continue;
        if (!S_ISDIR(st.st_mode)) unlink(p);
        else if (depth > 0) remove_folder(p, depth - 1);
    }
    closedir(d);
    rmdir(path);
}

static int is_folder(const char *path, struct stat *st) { return !lstat(path, st) && S_ISDIR(st->st_mode); }

/* app: the app's data folder. 0: done, or nothing to do */
int keep_settings(const char *app) {
    char kept[300], fresh[300], a[300], b[320];
    struct stat st;
    in_state(kept, sizeof kept, "kept");
    in_state(fresh, sizeof fresh, "keeping");
    snprintf(a, sizeof a, "%s/files/settings", app);
    if (!is_folder(a, &st)) { say("no settings of the app to keep"); return 0; }
    /* settings kept by an update that didn't finish: the app's newer ones go over them */
    const char *to = is_folder(kept, &st) ? kept : fresh;
    if (to == fresh) remove_folder(fresh, 2);
    Copy c = { getuid(), getgid(), 0, 0, 0, KEEP_FILES };
    snprintf(b, sizeof b, "%s/x", to);
    mkdir_for(b);
    for (int i = 0; i < 2; i++) {
        snprintf(a, sizeof a, "%s/%s", app, KEEP[i]);
        snprintf(b, sizeof b, "%s/%s", to, KEEP[i]);
        if (!is_folder(a, &st)) continue;
        if (folder(b, &st, c.uid, c.gid)) c.failed++;
        else copy_folder(a, b, i == 0, &c);
    }
    if (to == fresh && rename(fresh, kept)) c.failed++;
    say("kept %d files of the app's settings and presets%s", c.copied, c.failed ? "; some couldn't be copied" : "");
    return c.failed > 0;
}

/* what the app has already is newer, and stays */
int put_back_settings(const char *app) {
    char kept[300], a[320], b[300];
    struct stat st, own;
    in_state(kept, sizeof kept, "kept");
    if (!is_folder(kept, &st)) { say("no kept settings to put back"); return 0; }
    if (!is_folder(app, &own)) { say("the app isn't installed: its settings stay kept"); return 1; }
    Copy c = { own.st_uid, own.st_gid, 1, 0, 0, KEEP_FILES };
    for (int i = 0; i < 2; i++) {
        snprintf(a, sizeof a, "%s/%s", kept, KEEP[i]);
        snprintf(b, sizeof b, "%s/%s", app, KEEP[i]);
        if (!is_folder(a, &st)) continue;
        if (folder(b, &st, c.uid, c.gid)) c.failed++;
        else copy_folder(a, b, i == 0, &c);
    }
    if (!c.failed) remove_folder(kept, 2);
    say("put %d files of the app's settings and presets back%s", c.copied, c.failed ? "; some couldn't be: they stay kept" : "");
    return c.failed > 0;
}
