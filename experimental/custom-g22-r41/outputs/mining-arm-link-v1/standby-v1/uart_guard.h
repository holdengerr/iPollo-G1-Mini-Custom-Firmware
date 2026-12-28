#ifndef G1_UART_GUARD_H
#define G1_UART_GUARD_H
#include "linux_custody.h"
#include <stdbool.h>
#include <stdint.h>

/* Dedicated private SOCK_SEQPACKET pair, SO_PASSCRED on both ends before
 * spawning the worker. The parent independently sets the same admission
 * identity and absolute CLOCK_MONOTONIC cutoff. Never reset after failure. */
struct uart_admission {
    uint64_t epoch,generation,until_ns;
    uint32_t session;
};
struct uart_guard {
    const struct pulse_writer *pulse;
    struct uart_admission admission;
    pid_t peer;
    int channel,uart,bus;
    unsigned step;
    uint64_t grant_end;
    bool failed,retired,granted,claimed;
};
/* Parent on readable release request only. Observe independently that the
 * bridge is released for this child and session, with continuing exclusion.
 * Return the new observation's CLOCK_MONOTONIC ns or zero on uncertainty. */
typedef uint64_t (*bridge_observe)(void *,pid_t,const struct uart_admission *);
struct bridge_pin { uint64_t fs,ino; };
bool paired_check(void *,pid_t,int,int,struct bridge_pin);
enum bridge_stage { CLAIMING, BUS_ONLY, OPENING_UART, OWNED, DROPPED };
/* All times absolute CLOCK_MONOTONIC ns. The caller retains the worker and
 * protection system through recovery. observe must independently verify
 * current board health, worker progress and phase-specific lease evidence.
 * Return the earliest evidence cutoff or zero. protect atomically refuses
 * renewal after the old cutoff. Neither callback may wait for worker IPC. */
struct parent_watch {
    uint64_t (*observe)(void *,pid_t,const struct uart_admission *,enum bridge_stage,int,int,uint64_t *sampled_ns);
    bool (*protect)(void *,uint64_t old_ns,uint64_t new_ns);
    bool (*trip)(void *);
};
struct awake_window { int64_t low,high,last; };
struct uart_parent {
    struct awake_window awake;
    bool (*grant_current)(void *);
    void *grant_ctx;
    /* Optional nonblocking diagnostic witness. Never contributes to protection. */
    bool (*capture_alive)(void *);
    void *capture_ctx;
    /* An observed conflicting boot is a veto. Silence supplies no credit. */
    bool capture_lost, startup_conflict;
    unsigned capture_loss_step;
    struct parent_watch watch;
    uint64_t lease,end;
    bool trip_requested,trip_accepted;
    struct bridge_pin pin;
    bridge_observe observe;
    void *ctx;
    struct uart_guard guard;
    struct g1_custody before,scan,release;
};
bool uart_guard_pair(int pair[2]);
bool uart_guard_arm(struct uart_guard *,pid_t,int,struct uart_admission);
/* -1 terminal, 0 pending (continue control), 1 authenticated grant. */
int uart_guard_grant(struct uart_guard *);
bool uart_guard_consume(struct uart_guard *);
bool uart_guard_request(struct uart_guard *,dev_t,int,int);
/* Dedicated parent. Call after arming, with current external protection
 * already active. Returns after release or terminal failure. */
/* Service at least every 4 ms between sessions, before arming the next.
 * Same absolute end across the series. No idle worker traffic allowed. */
bool uart_parent_idle(struct uart_parent *);
bool uart_parent_run(struct uart_parent *,struct parent_watch,uint64_t lease,uint64_t end);
/* Worker only, after UART close and bridge drop. Waits for parent receipt. */
bool uart_guard_retire(struct uart_guard *,uint64_t,uint64_t,uint32_t);
bool uart_parent_arm(struct uart_parent *,pid_t,int,struct uart_admission,
                     const struct g1_custody *,struct bridge_pin,bridge_observe,void *);
#endif
