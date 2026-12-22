#ifndef DISPATCH_H
#define DISPATCH_H
#include "output.h"
#include "scheduler.h"

/* Single foreground owner. Monotonic milliseconds. The transport owns
 * independent fail-safe supervision, drain evidence and mailbox acquisition. */
struct dispatch {
    struct output transport;
    struct scheduler *schedule;
    uint64_t rail_by, rail_start, rail_limit, ack_by, start_by, last;
    uint32_t ack_ms, rail_ms, awaiting_start;
    bool core_due, core_active, draining, ack_inflight;
};
enum sd_action { SD_ERROR=-1, SD_WAIT=0, SD_OK=1 };
bool sd_init(struct dispatch *,const struct output *,struct scheduler *,uint32_t ack_ms,uint32_t rail_ms);
bool sd_tick(struct dispatch *);
bool sd_due(struct dispatch *,uint64_t latest_start);
bool sd_drain(struct dispatch *); /* Only upon hardware TX-empty receipt. */
/* OK reserves exclusive request ownership. The bridge actor supplies idle
 * evidence and holds its own exclusive lock through the request. */
int sd_core(struct dispatch *,bool mailbox_idle);
bool sd_complete(struct dispatch *,uint64_t reply,uint64_t tach,const uint32_t rpm[4],uint32_t mv,bool control);
/* Rebind only the pool, with a fresh connection ID. Login required again. */
bool sd_reconnect(struct dispatch *,uint64_t connection);
/* Call only after servicing inbound messages and obtaining exclusive write
 * readiness. The emit callback must start the write here, never defer. */
bool sd_replace(const struct dispatch *);
int sd_write(struct dispatch *,const uint8_t refresh_seed[8]);
#endif
