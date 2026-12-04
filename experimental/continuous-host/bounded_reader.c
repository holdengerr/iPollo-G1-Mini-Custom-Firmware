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

/* Run one pinned witness reader with a hard wall deadline. Persist bytes as
 * they arrive, then report success only after the child has exited and reaped.
 * Exit 124 means deadline; 125 means the child could not be reaped promptly. */
static long long milliseconds(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return -1;
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int reap(pid_t child, int *status, long long deadline) {
    for (;;) {
        pid_t r = waitpid(child, status, WNOHANG);
        if (r == child) return 1;
        if (r < 0 && errno == ECHILD) return 0;
        if (r < 0 && errno != EINTR) return 0;
        if (milliseconds() >= deadline) return 0;
        struct timespec delay = {.tv_sec = 0, .tv_nsec = 10000000};
        nanosleep(&delay, NULL);
    }
}

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: bounded_reader READER BOOT TRANSCRIPT DEADLINE_MS\n");
        return 2;
    }
    char *end = NULL;
    long limit = strtol(argv[4], &end, 10);
    if (!end || *end || limit < 50 || limit > 5000) return 2;
    int out = open(argv[3], O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (out < 0) return 2;
    int pipefd[2];
    if (pipe(pipefd) != 0) { close(out); return 2; }
    pid_t child = fork();
    if (child < 0) { close(pipefd[0]); close(pipefd[1]); close(out); return 2; }
    if (child == 0) {
        (void)setpgid(0, 0);
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]); close(out);
        execl(argv[1], argv[1], argv[2], (char *)NULL);
        _exit(127);
    }
    (void)setpgid(child, child);
    close(pipefd[1]);
    long long deadline = milliseconds() + limit;
    size_t total = 0;
    int timed_out = 0, eof = 0, write_error = 0, status = 0;
    while (!eof && milliseconds() < deadline) {
        long long left = deadline - milliseconds();
        struct pollfd p = {.fd = pipefd[0], .events = POLLIN | POLLHUP};
        int rc = poll(&p, 1, left > 0 ? (int)left : 0);
        if (rc < 0 && errno == EINTR) continue;
        if (rc <= 0) break;
        if (p.revents & (POLLIN | POLLHUP)) {
            char buf[512];
            ssize_t n = read(pipefd[0], buf, sizeof(buf));
            if (n == 0) { eof = 1; break; }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0) break;
            total += (size_t)n;
            if (total > 8192 || write(out, buf, (size_t)n) != n) {
                write_error = 1; break;
            }
        }
    }
    if (!eof && milliseconds() >= deadline) timed_out = 1;
    close(pipefd[0]);
    if (fsync(out) != 0) write_error = 1;
    close(out);
    int reaped = reap(child, &status, milliseconds() + 20);
    if (!reaped) {
        (void)kill(-child, SIGKILL); (void)kill(child, SIGKILL);
        reaped = reap(child, &status, milliseconds() + 200);
        if (!reaped) return 125;
    }
    if (timed_out) return 124;
    if (write_error) return 3;
    if (!WIFEXITED(status)) return 4;
    return WEXITSTATUS(status);
}
