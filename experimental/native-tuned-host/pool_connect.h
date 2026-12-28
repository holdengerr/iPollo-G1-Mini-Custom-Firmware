#ifndef G1_POOL_CONNECT_H
#define G1_POOL_CONNECT_H
#include <stdint.h>
#include <sys/socket.h>

/* Caller owns immutable NUL-terminated strings through return. Printable ASCII
 * excluding quotes and backslashes. The password may be empty. */
struct g1_pool_login { const char *user, *pass, *agent; };

/* Single plain TCP attempt. Caller supplies a trusted pre-resolved IPv4/IPv6
 * endpoint and absolute CLOCK_MONOTONIC deadline in ms, at most 5 s away.
 * On success the caller owns a nonblocking CLOEXEC socket with exactly one
 * login written and no input consumed. Pass to nr_attach/nr_reconnect.
 * A socket is NOT proof of authentication. Failure returns -1 and closes
 * any new socket. A login might have reached the peer. Never auto-retry. */
int g1_pool_open(const struct sockaddr *endpoint, socklen_t length,
                 const struct g1_pool_login *login, uint64_t end_ms);
#endif
