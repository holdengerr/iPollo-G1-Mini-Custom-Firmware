#ifndef MINI_COMPACT_H
#define MINI_COMPACT_H

#include <stdint.h>
#define LL_UNKNOWN UINT32_MAX
enum { LL_CAPACITY=64, LL_OPEN=0, LL_WORK, LL_REBUILD, LL_MODE };
enum { CG_OK, CG_GAP, CG_ORDER, CG_EXHAUSTED, CG_FULL, CG_INDEX };
/* One synchronous FIFO. Each segment begins with both cursors at zero.
 * State can be copied to the host with identical layout or encoded explicitly.
 * TX is pinned from selection to return. No IRQ mutates the queue or recorder. */
struct ll {
    uint32_t generation, serial, polls;
    uint16_t positive, extracted, enqueued, first_tx, retries, ack_sent, ack_unsent;
    uint16_t origin_unknown, origin_other;
    uint8_t peak, pending, fault, ready, staged, tx, closed, reset_reason;
    uint8_t clear_sent, clear_unsent;
};
_Static_assert(sizeof(struct ll)==40,"recorder extent");
void ll_init(struct ll *,uint32_t);
void ll_poll(struct ll *,int);
void ll_extract(struct ll *,uint32_t);
int ll_enqueue(struct ll *,unsigned);
void ll_tx_start(struct ll *,unsigned);
void ll_tx_done(struct ll *,unsigned);
void ll_retire(struct ll *,unsigned);
void ll_gap(struct ll *);
void ll_check(struct ll *,unsigned depth,unsigned producer,unsigned consumer);
void ll_snapshot(struct ll *,struct ll *);
void ll_close(struct ll *,unsigned reason,struct ll *);
#endif
