#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Exit: 0 completed, 20 helper failure, 124 deadline, 125 output cap,
 * 126 supervisor failure. Stdout is emitted only for a successful helper. */
static long long milliseconds(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return -1;
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int kill_reap(pid_t child) {
    (void)kill(-child, SIGKILL);
    (void)kill(child, SIGKILL);
    int status;
    struct timespec pause_for = {.tv_sec=0, .tv_nsec=10000000};
    long long deadline = milliseconds() + 100;
    while (milliseconds() < deadline) {
        pid_t r = waitpid(child, &status, WNOHANG);
        if (r == child || (r < 0 && errno == ECHILD)) return 1;
        if (r < 0 && errno != EINTR) break;
        (void)nanosleep(&pause_for, NULL);
    }
    return 0;
}
static int stop(pid_t child, int code, const char *reason) {
    if (!kill_reap(child)) {
        fprintf(stderr, "ledger_supervisor=unreaped_after_%s pid=%ld pgid=%ld\n",
                reason, (long)child, (long)child);
        return 127;
    }
    fprintf(stderr, "ledger_supervisor=%s\n", reason);
    return code;
}
int main(int argc, char **argv) {
    if (argc < 5 || strcmp(argv[1], "5000") || strcmp(argv[2], "256") ||
        argv[3][0] != '/') {
        fputs("ledger_supervisor=invocation\n", stderr); return 126;
    }
    int fds[2];
    if (pipe(fds) != 0) return 126;
    long long deadline = milliseconds() + 5000;
    if (deadline < 5000) return 126;
    pid_t child = fork();
    if (child < 0) return 126;
    if (child == 0) {
        (void)setpgid(0, 0);
        (void)close(fds[0]);
        if (dup2(fds[1], STDOUT_FILENO) < 0) _exit(126);
        (void)close(fds[1]);
        int nullfd = open("/dev/null", O_WRONLY);
        if (nullfd >= 0) { (void)dup2(nullfd, STDERR_FILENO); (void)close(nullfd); }
        execv(argv[3], &argv[3]);
        _exit(126);
    }
    (void)setpgid(child, child);
    (void)close(fds[1]);
    int flags = fcntl(fds[0], F_GETFL, 0);
    if (flags < 0 || fcntl(fds[0], F_SETFL, flags | O_NONBLOCK) < 0)
        return stop(child, 126, "pipe_setup");
    char output[257]; size_t used = 0;
    int status = 0, reaped = 0, eof = 0;
    while (!reaped || !eof) {
        long long remaining = deadline - milliseconds();
        if (remaining <= 0) return stop(child, 124, "timeout");
        struct pollfd pfd = {.fd=fds[0], .events=POLLIN|POLLHUP};
        int waitms = remaining > 25 ? 25 : (int)remaining;
        int pr = poll(&pfd, 1, waitms);
        if (pr < 0 && errno != EINTR) return stop(child, 126, "poll");
        if (pr > 0 && (pfd.revents & (POLLIN|POLLHUP|POLLERR))) {
            for (;;) {
                char chunk[128]; ssize_t n = read(fds[0], chunk, sizeof(chunk));
                if (n > 0) {
                    if (used + (size_t)n > 256) return stop(child, 125, "output_cap");
                    memcpy(output + used, chunk, (size_t)n); used += (size_t)n;
                } else if (n == 0) { eof = 1; break; }
                else if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) break;
                else return stop(child, 126, "read");
            }
        }
        if (!reaped) {
            pid_t r = waitpid(child, &status, WNOHANG);
            if (r == child) reaped = 1;
            else if (r < 0 && errno != EINTR) return stop(child, 126, "reap");
        }
    }
    (void)close(fds[0]);
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fputs("ledger_supervisor=helper_failure\n", stderr); return 20;
    }
    if (fwrite(output, 1, used, stdout) != used || fflush(stdout) != 0) return 126;
    return 0;
}
