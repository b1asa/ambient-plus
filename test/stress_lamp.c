/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Stress test of the lamp commands (test/safety_check.sh runs it): many of them through the service-call fallback
 * and through a pretend lamp helper that works, dies, hangs or never starts. Checks: no file handles left open, no
 * child processes left, no command stalls the caller for more than the protocol's 1 s reply wait (2.5 s once, for a
 * helper that never says it is ready). Links the service's modules (not main.c), with every outside path in a temporary folder. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../src/ambientd.h"

static char T[256];
static int fails;
static void at(char *b, int n, const char *rel) { snprintf(b, n, "%s/%s", T, rel); }
static void put(const char *rel, const char *text, int mode) {
    char p[400]; at(p, sizeof p, rel);
    FILE *f = fopen(p, "w"); fputs(text, f); fclose(f); chmod(p, mode);
}
static int open_fds(void) { int n = 0; for (int fd = 0; fd < 1024; fd++) if (fcntl(fd, F_GETFD) != -1) n++; return n; }
static int children_left(void) {
    int st; pid_t p = waitpid(-1, &st, WNOHANG);
    if (p == -1 && errno == ECHILD) return 0;
    return 1;
}
static double now_s(void) { struct timeval tv; gettimeofday(&tv, NULL); return tv.tv_sec + tv.tv_usec / 1e6; }
static long count_in_log(const char *what) {
    fflush(stdout);
    char p[400]; at(p, sizeof p, "say.log");
    FILE *f = fopen(p, "r"); if (!f) return -1;
    char line[400]; long n = 0;
    while (fgets(line, sizeof line, f)) if (strstr(line, what)) n++;
    fclose(f); return n;
}

static void run(const char *name, const char *helper_mode, int n, int sync_every, double allowed) {
    put("helper_mode", helper_mode, 0644);
    int fds0 = open_fds();
    long ready0 = count_in_log("lamp helper ready"), fall0 = count_in_log("didn't start");
    double t0 = now_s(), worst = 0;
    for (int i = 0; i < n; i++) {
        int confirm = sync_every && i % sync_every == 0;
        double a = now_s();
        if (i & 1) light_config(5, 1 + i % 20, confirm); else light_rgb(i & 255, (i * 7) & 255, (i * 13) & 255, confirm);
        double d = now_s() - a;
        if (d > worst) worst = d;
    }
    double total = now_s() - t0;
    wait_pending(); reap(); helper_stop(0);
    int fds1 = open_fds(), kids = children_left();
    long ready = count_in_log("lamp helper ready") - ready0, fall = count_in_log("didn't start") - fall0;
    int bad = fds1 != fds0 || kids || worst > allowed;
    if (bad) fails++;
    fprintf(stderr, "%-34s %5d commands in %6.2f s, slowest %.3f s; helper starts %ld, failed starts %ld; "
            "open files %d -> %d; children left %d  %s\n", name, n, total, worst, ready, fall, fds0, fds1, kids,
            bad ? "FAIL" : "ok");
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);   /* as the service does (a dead helper's pipe) */
    snprintf(T, sizeof T, "/tmp/ap-stress-XXXXXX");
    if (!mkdtemp(T)) return 2;
    char p[400];
    at(p, sizeof p, "say.log");
    if (!freopen(p, "w", stdout)) return 2;
    paths_default();
    at(p, sizeof p, "bin"); mkdir(p, 0755);
    at(p, sizeof p, "state"); mkdir(p, 0755);
    at(p, sizeof p, "pub"); mkdir(p, 0755);
    at(p, sizeof p, "settings"); mkdir(p, 0755);
    put("bin/service", "#!/bin/sh\nexit 0\n", 0755);
    /* the pretend helper: its behaviour from helper_mode */
    char helper[2000];
    snprintf(helper, sizeof helper,
        "#!/bin/sh\nmode=$(cat %s/helper_mode)\n"
        "case $mode in\n"
        "  noready) sleep 4; exit 0 ;;\n"
        "  hang) echo ready; exec sleep 30 ;;\n"
        "  dies) echo ready; n=0; while read l; do n=$((n+1)); [ $n -ge 50 ] && exit 0; case \"$l\" in *sync) echo ok;; esac; done ;;\n"
        "  *) echo ready; while read l; do case \"$l\" in *sync) echo ok;; esac; done ;;\n"
        "esac\n", T);
    put("bin/helper", helper, 0755);
    put("app.apk", "not really an apk\n", 0644);
    at(P.service, sizeof P.service, "bin/service");
    at(P.logcat, sizeof P.logcat, "bin/none");
    at(P.getprop, sizeof P.getprop, "bin/none");
    at(P.hmgapi, sizeof P.hmgapi, "hmgapi");
    at(P.build_prop, sizeof P.build_prop, "build.prop");
    at(P.state, sizeof P.state, "state");
    at(P.pub, sizeof P.pub, "pub");
    at(P.apk, sizeof P.apk, "app.apk");
    for (int i = 0; i < 3; i++) P.usb[i][0] = 0;
    at(p, sizeof p, "settings");
    settings_load(p);

    /* the helper path first (a failed start marks the helper failed for good, as the spec says) */
    at(P.app_process, sizeof P.app_process, "bin/helper");
    run("helper works", "good", 20000, 10, 1.1);
    run("helper works, every command synced", "good", 3000, 1, 1.1);
    run("helper dies every 50 lines", "dies", 2000, 10, 1.1);
    run("helper hangs (stops reading)", "hang", 30000, 0, 1.1);
    run("helper hangs, synced commands", "hang", 6, 2, 1.1);
    run("helper never says ready (then service call)", "noready", 500, 10, 2.8);
    /* the fallback: one `service call` at a time */
    at(P.app_process, sizeof P.app_process, "bin/no-app-process");
    run("no helper: service call", "good", 2000, 10, 1.1);
    fprintf(stderr, "%s\n", fails ? "lamp stress: FAILED (its folder kept)" : "lamp stress: all ok");
    if (!fails) { char rm[300]; snprintf(rm, sizeof rm, "rm -rf '%s'", T); if (system(rm)) return 1; }
    return fails != 0;
}
