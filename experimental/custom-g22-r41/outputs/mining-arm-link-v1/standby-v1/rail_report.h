#ifndef G1_RAIL_REPORT_H
#define G1_RAIL_REPORT_H
#include <stdint.h>
#include <stdbool.h>
#include <stdatomic.h>
/* Snapshot of the first host-side rejection. No MCU ACK or voltage inference.
 * The counters are the last reconciled endpoint, not a post-failure read. */
enum rail_rejection {
    RR_NONE, RR_BOUNDARY, RR_SYSCALL, RR_SHORT, RR_MAILBOX,
    RR_ZERO_WORD, RR_RANGE, RR_REPEAT, RR_CONFIRM
};
struct rail_fault {
    enum rail_rejection reason;
    /* For a boundary failure the last transfer may belong to a completed
     * attempt. No data from that attempt is evidence of a new reading. */
    unsigned last_phase;
    unsigned step, confirmation_words; /* attempted slots, including partial */
    /* Final confirmation attempt only. Primary return/error above belong
     * to the mailbox. A complete last transfer can precede a guard failure. */
    struct {
        uint64_t pointer_ns, pointer_end_ns, read_ns, read_end_ns;
        uint32_t address, expected, word;
        int pointer_rc, pointer_errno, read_rc, read_errno, clock_errno;
        unsigned reason;
        bool present, complete;
    } confirmation;
    int returned, error;
    /* Raw host CLOCK_MONOTONIC stamps may be absent (0) or rejected by
     * the bridge. These bracket calls, never regulator conversion times. */
    uint64_t issue_begin_ns, issue_end_ns, fetch_begin_ns, fetch_end_ns;
    uint32_t baseline_word;
    bool baseline_complete;
    uint32_t first_word;
    bool first_complete;
    uint64_t prior_total, prior_commands;
};

/* Single worker per fresh shared mapping. Advisory only. A partial record
 * dies with its writer and must never be read or used to renew a lease. */
struct rail_report {
    uint64_t epoch, generation;
    uint32_t session;
    struct rail_fault fault;
};
struct rail_slot {
    atomic_uint committed;
    struct rail_report report;
};
_Static_assert(ATOMIC_INT_LOCK_FREE==2,"rail publication must not block");
static inline void rail_publish(struct rail_slot *s,struct rail_report r) {
    if (!s || !r.epoch || !r.generation || !r.session || !r.fault.reason ||
        atomic_load_explicit(&s->committed,memory_order_relaxed)) return;
    s->report=r;
    atomic_store_explicit(&s->committed,1,memory_order_release);
}
static inline bool rail_snapshot(const struct rail_slot *s,struct rail_report *out) {
    if (!s || !out || atomic_load_explicit(&s->committed,memory_order_acquire)!=1) return false;
    *out=s->report;
    return true;
}
/* The first report belongs to a fork, which may span several admissions.
 * Preserve its original tags even when it cannot describe the final one. */
enum rail_match { RAIL_ABSENT, RAIL_OTHER, RAIL_MATCH };
struct rail_archive {
    enum rail_match match;
    struct rail_report first;
};
static inline struct rail_archive rail_collect(const struct rail_slot *slot,
        uint64_t epoch,uint64_t generation,uint32_t session) {
    struct rail_archive a={0};
    if (!rail_snapshot(slot,&a.first)) return a;
    const struct rail_report *r=&a.first;
    a.match=epoch && generation && session && r->epoch==epoch &&
        r->generation==generation && r->session==session &&
        r->fault.reason>RR_NONE && r->fault.reason<=RR_CONFIRM ? RAIL_MATCH : RAIL_OTHER;
    return a;
}
#endif
