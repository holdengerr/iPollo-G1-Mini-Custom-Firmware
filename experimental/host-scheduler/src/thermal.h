#ifndef G1_THERMAL_GATE_H
#define G1_THERMAL_GATE_H
#include "dispatch.h"
#include "supervisor.h"
#include "query.h"

/* The evidence owner must re-assert an independently established upper bound
 * on sensor capture through the completed receiver callback on every check.
 * Include MCU queueing, FIFO, wire, kernel buffering, owner delay and clock
 * rounding. Zero is unqualified. Never derive this from turn counts. */
struct tg_sample {
    struct sv_frame frame;
    uint64_t reference;
    uint32_t session, bound_ms;
};
typedef bool (*tg_source)(void *,struct tg_sample *);
struct tg {
    struct sv supervisor;
    struct dispatch serial;
    tg_source evidence;
    void *ctx;
    uint64_t reference, floor;
    uint32_t bound_ms, selected;
    uint16_t bcd;
    bool attached;
    struct tq_host query;
};
uint32_t tg_mv(uint32_t);
bool tg_post_input(const struct receiver *,const uint8_t *,size_t);
bool tg_begin(struct tg *,struct native_host *,tg_source,void *,
              uint32_t budget,uint64_t end,uint32_t jobs);
bool tg_step(struct tg *,struct sv_event);
bool tg_ready(const struct tg *); /* Structural state only. Never a write permit. */
bool tg_attach(struct tg *,struct scheduler *,bool (*)(void *,enum output_kind,const void *,size_t),
               uint32_t ack_ms,uint32_t rail_ms);
int tg_write(struct tg *,const uint8_t refresh_seed[8]);
#endif
