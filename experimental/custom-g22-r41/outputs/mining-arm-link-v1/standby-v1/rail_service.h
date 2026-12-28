#ifndef G1_RAIL_SERVICE_H
#define G1_RAIL_SERVICE_H
#include "reactor.h"
enum { ACTIVE_RAIL_MS=270, ACTIVE_ACK_MS=300 };
/* One zero-initialized actor per session. Provider holds exclusive custody
 * throughout. prepare verifies idle, saves baseline and confirms DATA0 clear.
 * issue publishes bridge sequence, fetch verifies matched reply and idle. */
struct rail_actor {
    void *ctx;
    struct rail_provider *provider;
    bool (*prepare)(void *,uint64_t start,uint32_t *baseline);
    bool (*issue)(void *,uint32_t);
    bool (*fetch)(void *,uint32_t *);
    struct nr *bound;
    uint64_t reservation, peak_ms, completed;
    uint32_t baseline;
    bool failed;
};
static inline void *rail_context(struct rail_actor *a) {
    return a->provider ? (void *)a->provider : a->ctx;
}
/* rail_by limits request start only. Pending replies run under the
 * active reservation and any earlier acknowledgement deadline. */
static inline uint64_t rail_reply_by(const struct dispatch *d) {
    if (!d->core_active || d->core_due) return 0;
    return d->ack_by && d->ack_by<d->rail_limit ? d->ack_by : d->rail_limit;
}
struct boot_bridge;
struct owner;
/* Implemented by the restart core only. */
bool rail_confirm_result(struct rail_provider *,struct boot_bridge *,const struct owner *,
                         uint64_t completed,uint64_t by_ms);
bool rail_service(struct nr *,struct rail_actor *);
#endif
