#ifndef G1_TUNED_POOL_H
#define G1_TUNED_POOL_H
#include "pool_settings.h"
#include "pool_parser.h"
#include <poll.h>

/* kind=GPP_INVALID only for local notifications. sent means the complete
 * submission line was accepted by the socket, not by the pool. canceled
 * means zero bytes were attempted successfully. A job may also cancel. */
struct tp_event {
    enum gpp_kind kind;
    struct gp_job job;
    bool clean,sent,canceled;
#ifdef REPLACE_RUN
    uint32_t policy;
#endif
    uint64_t token,at_ms;
    uint32_t request;
};

enum { TP_LIVE=32 };
struct tp_pending {
    uint64_t token,by;
    uint32_t request;
};
struct tp_pool {
    int fd;
    bool authenticated,opened,failed,notified,template_pending;
    uint64_t generation,sequence,control_by,line_by,write_by;
    uint32_t next_id;
    unsigned live,used,queued,offset,slot;
    struct tp_pending pending[GP_PENDING];
    struct gp_job jobs[TP_LIVE];
    char rx[GPP_MAX_LINE+2],tx[GP_LINE];
    uint32_t expires;
};
/* Fresh zeroed storage; one bounded connect and login send before active
 * work. Absolute CLOCK_MONOTONIC ms deadline no more than 5s ahead.
 * Login acceptance is reported separately. No automatic replay. */
int tp_open(struct tp_pool *,const struct pool_settings *,uint64_t generation,uint64_t deadline_ms);
short tp_events(const struct tp_pool *);
/* Service on every turn (including timeout turns), until 0 or turn budget.
 * 1 event, 0 nothing now, -1 terminal. On terminal failure retain pending
 * tokens for unknown-disposition accounting before discarding the pool. */
int tp_pump(struct tp_pool *,struct tp_event *);
/* Caller independently verifies proof first. 1 queued, 0 backpressure,
 * -2 obsolete, -1 terminal. Request becomes pending immediately. */
int tp_submit(struct tp_pool *,const struct gp_job *,const uint8_t proof[186],
              uint64_t token,uint32_t *request);
void tp_close(struct tp_pool *);
#endif
