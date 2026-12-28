#ifndef G1_DEBUG_CHILD_H
#define G1_DEBUG_CHILD_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* Zero once per capture. Sole direct parent and reaper, SIGCHLD default.
 * Before worker sockets/threads and only after independently confirming
 * vacant diagnostic UART, protected standby, pinned executable and resources.
 * All nonstandard parent descriptors must be CLOEXEC. No service control. */
struct debug_child {
    pid_t pid, owner;
    int fd, status;
    uint64_t arm_by, end, reap_by;
    bool ready, stopping, reaped, failed, closed, rolling, startup_seen;
};
bool debug_spawn(struct debug_child *, const char *exe, const char *stage,
                 const char *boot, unsigned window_ms, uint64_t arm_by_ns);
/* Bounded rolling diagnostic only. Fresh boot id and owned 0700
 * directory fd (CLOEXEC) required. Never truncate an existing rolling.log. */
bool debug_roll_spawn(struct debug_child *,int directory,const char *exe,const char *boot,
                      unsigned window_ms,uint64_t arm_by_ns);
/* Pending = 0, ready (or clean controlled retirement) = 1, failed = -1.
 * Continue retirement polling on a failed stream until reaped or escalated.
 * Timeout never licenses another receiver or a signal to a recycled PID. */
int debug_check(struct debug_child *);
int debug_retire(struct debug_child *, uint64_t reap_by_ns);
#endif
