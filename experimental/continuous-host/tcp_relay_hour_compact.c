/* Bounded-connect TCP relay with a parent that positively reaps its child. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <unistd.h>

static volatile sig_atomic_t child_pid = -1;

static void stop_child(int signum)
{
    (void)signum;
    if (child_pid > 0) kill((pid_t)child_pid, SIGTERM);
}

static int put_all(int fd, const char *data, size_t size)
{
    while (size) {
        ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        data += n; size -= (size_t)n;
    }
    return 0;
}

static int relay_session(int argc, char **argv)
{
    if (argc != 3) return 2;
    signal(SIGPIPE, SIG_IGN);
    /* Bounds DNS resolution and blocking TCP connect, including an unreachable peer. */
    alarm(5);
#ifdef G1_TEST_DIAL_DELAY_SECONDS
    sleep(G1_TEST_DIAL_DELAY_SECONDS);
#endif
    struct addrinfo hints = {.ai_family = AF_UNSPEC, .ai_socktype = SOCK_STREAM};
    struct addrinfo *head = NULL;
    if (getaddrinfo(argv[1], argv[2], &hints, &head)) return 2;
    int sock = -1;
    for (struct addrinfo *p = head; p; p = p->ai_next) {
        int candidate = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (candidate < 0) continue;
        if (connect(candidate, p->ai_addr, p->ai_addrlen) == 0) { sock = candidate; break; }
        close(candidate);
    }
    freeaddrinfo(head);
    if (sock < 0) return 1;
    alarm(0);
    char buffer[4096];
    size_t received_bytes = 0;
    for (;;) {
        fd_set ready; FD_ZERO(&ready); FD_SET(STDIN_FILENO, &ready); FD_SET(sock, &ready);
        int maximum = sock > STDIN_FILENO ? sock : STDIN_FILENO;
        int selected = select(maximum + 1, &ready, NULL, NULL, NULL);
        if (selected < 0 && errno == EINTR) continue;
        if (selected <= 0) break;
        if (FD_ISSET(STDIN_FILENO, &ready)) {
            ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer));
            if (n <= 0 || put_all(sock, buffer, (size_t)n)) break;
        }
        if (FD_ISSET(sock, &ready)) {
            ssize_t n = read(sock, buffer, sizeof(buffer));
            if (n <= 0 || received_bytes + (size_t)n > 262144 ||
                put_all(STDOUT_FILENO, buffer, (size_t)n)) break;
            received_bytes += (size_t)n;
        }
    }
    close(sock);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    signal(SIGTERM, stop_child);
    signal(SIGINT, stop_child);
    pid_t pid = fork();
    if (pid < 0) return 2;
    if (pid == 0) {
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        return relay_session(argc, argv);
    }
    child_pid = pid;
    int status = 0;
    for (;;) {
        pid_t waited = waitpid(pid, &status, 0);
        if (waited == pid) break;
        if (waited < 0 && errno == EINTR) continue;
        return 2;
    }
    child_pid = -1;
    fputs("G1_RELAY_EXIT_V1\n", stdout);
    fflush(stdout);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
