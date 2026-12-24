/* Sample data for the README's screenshots, on the Android emulator only (tools/screenshots.sh). It serves the app's
 * meter socket, the abstract "ambient-plus.meter" that ambientd serves on the car, and sends the lines it was given,
 * over and over, five times a second, to whoever connects. It detaches itself, as adb's shell hangs up on what it
 * leaves running. It is not part of the mod and never runs on a car.
 *
 *   screenshot_feed '<line>' ['<line>' ...]
 *
 * Lines as ambientd sends them: "lamp rrggbb level", "speed <in the shown unit> <i>", or a meter line
 * "db avg_db beat_peak beats selected_band nbands band_db..." (MeterView.update). */
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: %s line...\n", argv[0]); return 2; }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    static const char name[] = "ambient-plus.meter";
    struct sockaddr_un a;
    memset(&a, 0, sizeof a);
    a.sun_family = AF_UNIX;
    memcpy(a.sun_path + 1, name, sizeof name - 1);           /* abstract: the path starts with a NUL */
    socklen_t len = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + sizeof name);
    int s = socket(AF_UNIX, SOCK_STREAM, 0), bound = -1;
    for (int i = 0; s >= 0 && i < 30 && (bound = bind(s, (struct sockaddr *)&a, len)); i++)
        usleep(100000);                                      /* a feed just stopped may still hold the name */
    if (s < 0 || bound || listen(s, 4)) { perror("meter socket"); return 1; }
    pid_t pid = fork();
    if (pid < 0) { perror("fork"); return 1; }
    if (pid > 0) return 0;                                   /* the socket is up: the caller can go on */
    setsid();
    for (;;) {
        int c = accept(s, NULL, NULL);
        if (c < 0) continue;
        for (int ok = 1; ok; usleep(200000)) {                 /* the app holds one connection at a time */
            for (int i = 1; i < argc && ok; i++) {
                char line[512];
                int n = snprintf(line, sizeof line, "%s\n", argv[i]);
                if (n <= 0 || n >= (int)sizeof line || write(c, line, (size_t)n) != n) ok = 0;
            }
        }
        close(c);
    }
}
