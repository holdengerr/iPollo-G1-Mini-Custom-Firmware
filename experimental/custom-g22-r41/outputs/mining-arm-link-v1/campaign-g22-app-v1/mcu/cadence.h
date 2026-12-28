#ifndef G1_CADENCE_H
#define G1_CADENCE_H
#include <stdint.h>
#include <stdbool.h>

/* Offline integration contract. No peripheral or assumed board frequency.
 * Both readings must be coherent, in milliseconds and independently qualified.
 * The witness needs its own liveness protection outside this foreground. */
struct tc_reading {
    uint64_t witness_ms;
    uint32_t elapsed_ms, reference;
};
bool tc_read(struct tc_reading *out);

struct tc_cadence {
    uint64_t witness_ms, origin_ms, sampled_ms;
    uint32_t tick, origin_tick, reference, sample_tick;
};
enum { TC_PERIOD_MS=500, TC_STEP_MS=50, TC_SKEW_MS=2 };

static inline bool tc_now(struct tc_cadence *c)
{
    struct tc_reading r={0};
    if (!tc_read(&r) || !r.reference) return false;
    if (!c->reference) {
        c->reference=r.reference;
        c->origin_ms=r.witness_ms;
        c->origin_tick=r.elapsed_ms;
    } else {
        if (r.reference!=c->reference || r.witness_ms<c->witness_ms ||
            r.witness_ms-c->witness_ms>TC_STEP_MS ||
            r.elapsed_ms-c->tick>TC_STEP_MS+2*TC_SKEW_MS) return false;
        /* Wrapped elapsed ticks must agree with an independent absolute
         * witness over the entire session, not just adjacent reads. */
        uint32_t delta=(r.elapsed_ms-c->origin_tick)-(uint32_t)(r.witness_ms-c->origin_ms);
        if (delta>TC_SKEW_MS && 0u-delta>TC_SKEW_MS) return false;
    }
    c->witness_ms=r.witness_ms;
    c->tick=r.elapsed_ms;
    return true;
}
#endif
