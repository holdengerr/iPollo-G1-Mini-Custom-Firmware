#ifndef G1_FOREGROUND_H
#define G1_FOREGROUND_H
#include "runtime.h"

/* Single activation after reviewed initialization delivery and UART custody.
 * Keep this object and the borrowed startup context stable until reaped. */
#include "recovery_join.h"
struct foreground {
    struct startup *start;
    struct native_host *host;
    struct pl_ledger *ledger;
    struct connection connector;
    struct scheduler scheduler;
    int pool;
    bool connecting,authenticated,ended,begun,reaped,failed_settlement;
    struct tg_sample initial;
    tg_source source;
    void *source_ctx;
    bool first;
    struct delivery_summary delivery;
    struct recovery_summary recovery;
    struct recovery_join join;
    bool (*record)(void *,const struct obs_report *);
    void *record_ctx;
};
/* Check retained history against the last settled activation before starting a writer. */
bool foreground_history(const struct owner *,const struct pl_ledger *,uint32_t);
/* Requires zeroed foreground, fresh host, same open ledger throughout owner lifetime and prefilled startup. */
bool foreground_begin(struct foreground *,struct startup *,struct native_host *,
                      struct pl_ledger *,uint64_t monotonic_end,tg_source,void *,
                      bool (*record)(void *,const struct obs_report *),void *);
/* Outer owner services protection, owner_tick and Stop before every turn.
 * Supply start->ready and authenticated in the next independent observation.
 * A false turn is terminal and requires immediate independent stop. */
bool foreground_turn(struct foreground *,struct demand);
void foreground_revoke(struct foreground *);
bool foreground_reap(struct foreground *);
#endif
