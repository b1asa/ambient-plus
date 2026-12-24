/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The clock, the log, small file helpers and child programs. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "ambientd.h"

volatile sig_atomic_t stop_flag;
char self_exe[256];

#define LOG_CAP 524288          /* bytes: then the log moves to ambientd.log.1 and a new one starts */

long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    while (nanosleep(&ts, &ts) && errno == EINTR && !stop_flag) {}
}

static FILE *logf;
static char log_path[200];
static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

static void log_name(char *b, int len) { snprintf(b, len, "%s/ambientd.log", P.state); }

int log_open(void) {
    log_name(log_path, sizeof log_path);
    mkdir_for(log_path);
    logf = fopen(log_path, "a");
    if (!logf) return -1;
    setvbuf(logf, NULL, _IOLBF, 0);
    fcntl(1, F_SETFL, fcntl(1, F_GETFL) | O_NONBLOCK);   /* never wait on whoever reads stdout */
    return 0;
}

void log_close(void) { if (logf) { fclose(logf); logf = NULL; } }

void say(const char *fmt, ...) {
    char msg[1024], line[1100];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int n = (int)strftime(line, 32, "%m-%d %H:%M:%S ", &tm);
    snprintf(line + n, sizeof line - n, "%s\n", msg);
    pthread_mutex_lock(&log_lock);
    fputs(line, stdout);
    if (fflush(stdout)) clearerr(stdout);
    if (logf && data_room) {
        fputs(line, logf);
        if (ftell(logf) > LOG_CAP) {
            char old[220];
            snprintf(old, sizeof old, "%s.1", log_path);
            fclose(logf);
            rename(log_path, old);
            logf = fopen(log_path, "a");
            if (logf) setvbuf(logf, NULL, _IOLBF, 0);
        }
    }
    pthread_mutex_unlock(&log_lock);
}

/* the last `lines` lines of a file holding `filter` (all lines when NULL), oldest first */
int file_tail(FILE *out, const char *path, int lines, const char *filter) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (lines < 1) lines = 40;
    if (lines > 400) lines = 400;
    static char ring[400][600];
    int n = 0, at_start = 1;
    char piece[600];
    while (fgets(piece, sizeof piece, f)) {    /* a long line comes in pieces; each piece is kept as read */
        int whole = strchr(piece, '\n') != NULL;
        if ((!filter || strstr(piece, filter)) && (at_start || !filter)) {
            snprintf(ring[n % lines], sizeof ring[0], "%s", piece);
            n++;
        }
        at_start = whole;
    }
    fclose(f);
    int first = n > lines ? n - lines : 0;
    for (int i = first; i < n; i++) {
        fputs(ring[i % lines], out);
        size_t l = strlen(ring[i % lines]);
        if (l && ring[i % lines][l - 1] != '\n' && i == n - 1) fputc('\n', out);
    }
    return n;
}

static int log_tail(FILE *out, int lines, const char *filter) {
    char path[200];
    log_name(path, sizeof path);
    return file_tail(out, path, lines, filter);
}

int log_print_tail(int lines, const char *filter) {
    char path[200];
    log_name(path, sizeof path);
    int n = log_tail(stdout, lines, filter && *filter ? filter : NULL);
    if (n < 0) { printf("No log yet (%s)\n", path); return 1; }
    if (n == 0) printf(filter && *filter ? "Nothing in the log holds \"%s\" yet\n" : "The log is empty%s\n", filter && *filter ? filter : "");
    return 0;
}

void log_copy_tail(FILE *out, int lines) { if (log_tail(out, lines, NULL) < 0) fputs("(no log)\n", out); }

void mkdir_for(const char *path) {
    char d[300];
    snprintf(d, sizeof d, "%s", path);
    char *sl = strrchr(d, '/');
    if (!sl || sl == d) return;
    *sl = 0;
    for (char *p = d + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(d, 0755); *p = '/'; }
    mkdir(d, 0755);
}

/* write beside, then rename over: a reader sees the old text or the new one, never half */
int write_atomic(const char *path, const char *text, int mode, int durable) {
    char tmp[320];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    mkdir_for(path);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, mode);
    if (fd < 0) return -1;
    fchmod(fd, mode);
    size_t len = strlen(text);
    int ok = write(fd, text, len) == (ssize_t)len;
    if (durable && ok) ok = fsync(fd) == 0;
    close(fd);
    if (!ok || rename(tmp, path)) { int e = errno; unlink(tmp); errno = e; return -1; }
    if (durable) {
        char d[300];
        snprintf(d, sizeof d, "%s", path);
        char *sl = strrchr(d, '/');
        if (sl) {
            *sl = 0;
            int dfd = open(*d ? d : "/", O_RDONLY | O_CLOEXEC);
            if (dfd >= 0) { fsync(dfd); close(dfd); }
        }
    }
    return 0;
}

int read_first_line(const char *path, char *buf, int len) {
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, len, f)) buf[0] = 0;
    fclose(f);
    buf[strcspn(buf, "\r\n")] = 0;
    return 0;
}

/* a child with stdin and stderr on /dev/null and stdout on out_fd (or /dev/null); exit 127 when it can't start */
pid_t spawn(char *const argv[], int out_fd, char *const envp[]) {
    pid_t p = fork();
    if (p == 0) {
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(out_fd >= 0 ? out_fd : nul, 1);
        dup2(nul, 2);
        if (envp) execve(argv[0], argv, envp);
        else execv(argv[0], argv);
        _exit(127);
    }
    return p;
}

int run_output(char *const argv[], char *out, int len) {
    int pfd[2], n = 0;
    out[0] = 0;
    if (pipe(pfd)) return -1;
    pid_t p = spawn(argv, pfd[1], NULL);
    close(pfd[1]);
    if (p < 0) { close(pfd[0]); return -1; }
    for (;;) {
        char tmp[512];
        ssize_t r = read(pfd[0], n < len - 1 ? out + n : tmp, n < len - 1 ? (size_t)(len - 1 - n) : sizeof tmp);
        if (r > 0) { if (n < len - 1) n += (int)r; continue; }
        if (r < 0 && errno == EINTR) continue;
        break;
    }
    out[n] = 0;
    close(pfd[0]);
    int st;
    if (waitpid(p, &st, 0) != p) return 0;      /* reaped elsewhere: the output is what counts */
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int first_output_line(const char *prog, const char *arg, char *out, int len) {
    char buf[512];
    char *argv[] = { (char *)prog, (char *)arg, NULL };
    run_output(argv, buf, sizeof buf);
    buf[strcspn(buf, "\r\n")] = 0;
    snprintf(out, len, "%s", buf[0] ? buf : "?");
    return 0;
}

/* ---------- outside paths and waits (ambientd.h): the car's, unless a test moves them ---------- */
Paths P;

void paths_default(void) {
    memset(&P, 0, sizeof P);
    strcpy(P.service, "/system/bin/service");
    strcpy(P.logcat, "/system/bin/logcat");
    strcpy(P.getprop, "/system/bin/getprop");
    strcpy(P.app_process, "/system/bin/app_process");
    strcpy(P.hmgapi, "/data/hmgapi");
    strcpy(P.build_prop, "/system/build.prop");
    strcpy(P.state, "/data/hmgapi/logs/ambient-plus");
    strcpy(P.pub, "/data/hmgapi/public/ambient-plus");
#ifdef AP_NEMESIS
    P.nemesis = 1;      /* folders of our own: NEMESIS empties a package's folder at every update */
    strcpy(P.state, "/data/ambient-plus");
    strcpy(P.pub, "/data/ambient-plus/public");
#endif
    strcpy(P.packages, "/data/nemesis/apps");
    strcpy(P.nemesis_tool, "/system/xbin/nemesis");
    strcpy(P.boot_id, "/proc/sys/kernel/random/boot_id");
    strcpy(P.asound, "/proc/asound");
    for (int i = 0; i < 3; i++) snprintf(P.usb[i], sizeof P.usb[i], "/storage/usb%d", i);
    P.read_wait_ms = 400;
    P.hold_ms = 2000;
    P.boot_retry_ms = 3000;
    P.check_ms = 5000;
    P.well_ms = 90000;
    snprintf(art_state_path, sizeof art_state_path, "%s/art_state", P.pub);
}
