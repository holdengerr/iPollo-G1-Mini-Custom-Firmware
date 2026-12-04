/* External monotonic deadline for a single bounded custom-host process group. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t requested_stop;

static void stop_handler(int signum) { requested_stop = signum; }

static uint64_t monotonic_ns(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now)) _exit(125);
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
}

int main(int argc, char **argv)
{
    if (argc < 4) return 2;
    char *end = NULL;
    long seconds = strtol(argv[1], &end, 10);
    if (!end || *end || seconds < 1 || seconds > 3600) return 2;
    int receipt = open(argv[2], O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (receipt < 0) return 2;
    uint64_t start = monotonic_ns();
    struct sigaction action = {.sa_handler = stop_handler};
    sigemptyset(&action.sa_mask);
    if (sigaction(SIGTERM, &action, NULL) || sigaction(SIGINT, &action, NULL)) return 2;
    pid_t child = fork();
    if (child < 0) return 2;
    if (child == 0) {
        setpgid(0, 0);
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        execvp(argv[3], &argv[3]);
        _exit(127);
    }
    (void)setpgid(child, child);
    int status = 0;
    const char *reason = "child_exit";
    const uint64_t deadline = start + (uint64_t)seconds * UINT64_C(1000000000);
    for (;;) {
        pid_t got = waitpid(child, &status, WNOHANG);
        if (got == child) break;
        if (got < 0 && errno != EINTR) return 125;
        if (requested_stop || monotonic_ns() >= deadline) {
            reason = requested_stop ? "external_stop" : "deadline";
            (void)kill(-child, SIGTERM);
            uint64_t grace = monotonic_ns() + UINT64_C(2000000000);
            while (monotonic_ns() < grace) {
                got = waitpid(child, &status, WNOHANG);
                if (got == child) break;
                struct timespec pause = {.tv_sec = 0, .tv_nsec = 20000000};
                nanosleep(&pause, NULL);
            }
            if (got != child) {
                (void)kill(-child, SIGKILL);
                while (waitpid(child, &status, 0) < 0 && errno == EINTR) { }
            }
            break;
        }
        struct timespec pause = {.tv_sec = 0, .tv_nsec = 20000000};
        nanosleep(&pause, NULL);
    }
    uint64_t finish = monotonic_ns();
    char line[256];
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    int length = snprintf(line, sizeof line,
                          "G1_HOUR_SUPERVISOR_V1 reason=%s start_monotonic_ns=%llu end_monotonic_ns=%llu child_status=%d\n",
                          reason, (unsigned long long)start, (unsigned long long)finish, code);
    if (length <= 0 || length >= (int)sizeof line || write(receipt, line, (size_t)length) != length) return 125;
    close(receipt);
    return strcmp(reason, "child_exit") == 0 ? code : 124;
}
