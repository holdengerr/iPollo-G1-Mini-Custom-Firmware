#ifndef STANDBY_OWNER_H
#define STANDBY_OWNER_H
#include "power.h"
#include "bundle.h"
#include <sys/types.h>

static inline bool restart_tag(uint32_t id) {
    return id>=0xa5000001u && id<=0xa5ffffffu;
}
/* One implementation in the pinned core, including for separately built
 * parent and device objects. Never wrap or silently choose a new ID. */
bool owner_session_allowed(uint32_t id,uint32_t highest);

/* CLOCK_BOOTTIME ms. An accepted stop is not an idle observation.
 * Providers are nonblocking and never reenter the owner. The independent
 * trip and cooling hold must survive loss of the owner. */
struct stop_ticket {
    uint64_t epoch,transition,deadline;
    uint32_t session;
};
struct idle_receipt {
    /* Copied by the provider at request acceptance, never reconstructed
     * from the current owner. The deadline identifies the stop even after
     * rundown has begun. It does not replace the observation expiry. */
    struct stop_ticket ticket;
    uint64_t first,observed,valid_until;
    bool continuous,load_low,rails_safe,cooled;
};
struct stop_channel {
    void *ctx;
    bool (*stop_and_cool)(void *,const struct stop_ticket *);
    void (*trip_and_cool)(void *);
    bool (*observe)(void *,struct idle_receipt *);
};
/* Most recent clean slot retirement. Partial starts can have missing
 * timestamps. Never use this history for control or protection. */
struct startup_history {
    uint64_t epoch,transition,publication,sent,floor_ms,arm,first,selected;
    uint32_t session,deferred;
    bool ready;
    uint64_t image_words,write_span_ms;
    bool attempted,written,sensor_ready,worker_begun;
    uint32_t prime_seq,ready_seq;
    uint64_t prime_begin_ns,ready_end_ns;
};
/* Session totals over received trace events. A missing tail is unknowable. */
struct recovery_summary {
    uint32_t observed, paired, superseded, interrupted;
    uint32_t job, turn, sequence, last_extract_turn, last_extract_id;
    uint64_t accepted_difficulty;
    uint32_t accepted, rejected, stale, displaced, conflicts;
    bool pending, gap;
};
struct delivery_summary {
    struct recovery_summary recovery;
    uint64_t epoch,transition;
    uint32_t session;
    uint64_t submissions,accepted_work,acks;
    uint32_t accepted,rejected,unknown,rows,unexamined,queued;
    uint64_t canceled_submits,suppressed,ack_attempts;
    bool ack_inflight,ack_unwritten,ack_uncertain;
};
/* One event loop. Call revoke synchronously before any potentially blocking
 * stop/fault persistence. Independent expiry must survive owner failure. */
struct owner {
    struct power power;
    struct stop_channel protection;
    struct stop_ticket stop;
    uint64_t stop_sent,last_idle;
    bool tripped;
    struct delivery_summary last_delivery;
    struct startup_history last_startup;
    struct bundle *bound;
    uint64_t delivered;
    bool reviewed;
    const struct nr *reactor;
    uint32_t mcu_session,last_started_job;
    /* Borrowed through owner_close. No reopen or swap between activations. */
    struct pl_ledger *session_ledger,*reserved_ledger;
    uint64_t last_reset_generation;
    unsigned settled_rows;
    uint32_t highest_session, reserved_session;
    uint64_t reserved_transition;
    const struct loader_tx *transfer;
    /* Survives work revocation. Cleared only after verified rundown. */
    struct device *custody;
    bool (*retire)(struct device *,struct owner *);
    int dir, file, marker;
    char path[4096];
    uint64_t (*clock_ms)(void *);
    pid_t pid;
    uint64_t sequence;
    struct foreground *pending;
    void (*cancel_pending)(struct foreground *);
    bool (*collect_pending)(struct foreground *);
    bool settlement_failed;
    void (*revoke)(void *);
    void *context;
};
bool delivery_live(const struct owner *,struct delivery_summary *);
/* Parent pins the directory before fork. Read-only journal witness only.
 * Never authorizes work or changes recovery eligibility. */
struct start_snapshot {
    uint64_t epoch,transition,sequence,record_ms;
    uint32_t highest;
    bool restart;
    dev_t filesystem;
    ino_t intent,marker;
};
bool owner_start_snapshot(int,const char *,struct start_snapshot *);
bool owner_start_current(int,const char *,const struct start_snapshot *);
bool owner_provision(const char *directory);
bool owner_open_protected(struct owner *,const char *,uint64_t,
                   void (*)(void *),uint64_t (*)(void *),void *,struct stop_channel);
/* Offline policy harness only. Cannot prepare device activation. */
bool owner_open(struct owner *, const char *directory, uint64_t now,
                void (*revoke)(void *), uint64_t (*clock_ms)(void *), void *context);
bool owner_bind_reviewed(struct owner *,uint64_t epoch,uint64_t transition,
                         const char *stage,const char *proposals,const char *approval,const struct bytes approved[PARTS]);
bool owner_bind(struct owner *,const char *,const struct bytes [PARTS]);
/* Synchronous local consumers only. A receipt means bytes accepted, never
 * proof of successful physical activation. No callback reentry permitted. */
typedef bool (*consume_fn)(void *,const struct bundle *,uint64_t,uint64_t,enum phase);
/* Reserve the independent build/session ID before initialization delivery.
 * Never issue a command based on a proposal or on a reservation alone. */
struct session_image { uint32_t id; struct bytes app,map; };
bool owner_reserve(struct owner *,uint64_t epoch,uint64_t transition,const struct session_image *);
bool owner_deliver(struct owner *,uint64_t epoch,uint64_t transition,consume_fn,void *);
/* Check immediately before one nonblocking work turn, after control service.
 * Inputs are the connector's original epoch and CONNECTING transition. */
bool owner_work_ready(struct owner *,uint64_t epoch,uint64_t connecting);
bool owner_permits(const struct nr *);
bool owner_output_current(const struct nr *);
bool owner_link(struct owner *,struct nr *,uint64_t epoch,uint64_t connecting);
bool owner_started(struct owner *,const struct nr *,uint64_t epoch,uint64_t connecting);
void owner_trip(struct owner *);
void owner_pool_failed(struct owner *);
bool owner_finish(struct owner *);
/* Retain owner, foreground and dependencies until close returns true. */
bool owner_close(struct owner *);
bool owner_request(struct owner *, uint64_t epoch, uint64_t transition,
                   enum intent, uint64_t now, uint64_t start_by);
struct demand owner_tick(struct owner *, const struct sample *, uint64_t now);
#endif
