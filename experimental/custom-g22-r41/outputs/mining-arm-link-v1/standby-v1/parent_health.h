#ifndef PARENT_HEALTH_H
#define PARENT_HEALTH_H
#include "uart_guard.h"
#include "worker_pulse.h"
#include "thermal.h"
#include "tach.h"
#include "tach_rate.h"
#include "scan_bound.h"
/* Single foreground parent. Prime tach before admission. Read the board
 * independently. Return zero on uncertain bridge ownership, sequence,
 * pending command, cooling or worker identity. Otherwise return the earliest
 * electrical, thermal, mailbox and phase cutoff in monotonic ns. */
struct parent_health {
    struct awake_window awake;
    uint64_t boot,owner,reference,epoch;
    pid_t worker;
    const struct worker_pulse *pulse;
    struct g1_tach tach;
    struct scan_bound scan;
    uint64_t prime_until;
    struct tach_rate observed; /* Diagnostic only. Ignore when failed or stale. */
    int cooling_fd;
    void *cooling_ctx; /* Keep board identity intact for release checks. */
    void *board;
    uint64_t (*read)(void *,const struct uart_admission *,enum bridge_stage,
                     int,int,struct tg_sample *);
    struct sv_frame last;
    enum bridge_stage last_stage;
    enum { PH_OK,PH_INPUT,PH_TACH,PH_BOARD,PH_CLOCK,PH_PULSE,PH_AGE,
           PH_FRAME,PH_SEQUENCE,PH_EXPIRY,PH_THERMAL_AGE,PH_WATCHDOG_AGE } rejection;
    uint64_t rejected_age_ns;
    uint64_t progress,report_until_ns;
    bool failed;
};
/* One file observation per turn at most. Service protection between calls.
 * Begin before fork with a zeroed reader plus verified boot/PID/birth.
 * Keep polling until the first protected parent turn. No lease renewal. */
enum g1_tach_result parent_tach_step(struct parent_health *);
static inline bool parent_tach_report(const struct parent_health *p,uint64_t now_ns,
                                      struct tach_report *out)
{
    return tach_rate_report(p?&p->observed:NULL,p?&p->tach:NULL,
        !p || p->failed || p->boot!=p->tach.boot,now_ns,p?p->report_until_ns:0,out);
}
/* Zero before prepare. One pair per direct fork. Bind child before
 * servicing its first protected idle turn. No parent-generated pulse. */
struct worker_link {
    struct worker_pulse *slot;
    struct pulse_writer writer;
    pid_t parent;
    int fd[2];
    int parent_capture_fd, parent_cooling_fd;
    /* Inherited immutable pre-fork snapshot. Storage survives child reap. */
    const struct g1_issue *sd_history;
    bool bound;
    struct rail_archive archived;
};
/* Only after protective handling, waitpid and final use of the worker pulse.
 * The caller supplies the actual waitpid return and final parent admission. */
bool worker_link_release(struct worker_link *,struct parent_health *,pid_t,
                         const struct uart_admission *);
/* Optional, once after release and outside protection deadlines. */
bool worker_link_export(const struct worker_link *,int private_run_dir);
bool worker_link_history(const struct worker_link *,const struct g1_issue **);
bool worker_link_prepare(struct worker_link *);
bool worker_link_child(struct worker_link *,struct uart_guard *,const struct pulse_writer **);
bool worker_link_parent(struct worker_link *,pid_t,struct parent_health *);
/* First launch only. Wait for the worker under the original external
 * lease without extending it, then run until release or trip. */
bool worker_link_run(struct worker_link *,struct uart_parent *,struct parent_health *,
                     struct parent_watch,uint64_t lease,uint64_t end);
uint64_t parent_health_observe(void *,pid_t,const struct uart_admission *,
                               enum bridge_stage,int,int,uint64_t *);
#endif
