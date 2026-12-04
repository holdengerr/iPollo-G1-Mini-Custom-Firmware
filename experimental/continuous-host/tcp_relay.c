/* Small static ARMv7 stdin/stdout TCP relay for one bounded Stratum session. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <netdb.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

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

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    signal(SIGPIPE, SIG_IGN);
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
    char buffer[4096];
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
            if (n <= 0 || put_all(STDOUT_FILENO, buffer, (size_t)n)) break;
        }
    }
    close(sock);
    return 0;
}
