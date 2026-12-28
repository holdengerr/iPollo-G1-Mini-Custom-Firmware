#ifndef G1_STOP_CLOCK_H
#define G1_STOP_CLOCK_H
#include <stdint.h>
#include <stdbool.h>

/* One boot, CLOCK_MONOTONIC, floor milliseconds. This bound never gates
 * the initial trip request. Only confirmation and successful completion depend on this. */
static inline bool g1_stop_by(uint64_t origin, uint64_t now, uint64_t *end)
{
    if (!origin || origin > UINT64_MAX-6000 || now < origin ||
        now-origin >= 6000 || !end) return false;
    *end=origin+6000;
    return true;
}

/* Also check after receipt. A pre-poll check can't bound a delayed receive. */
static inline bool g1_stop_accept(uint64_t trip, uint64_t now, uint64_t by)
{
    uint64_t ceiling;
    return g1_stop_by(trip,now,&ceiling) && now-trip < 1000 &&
           now < by && by <= ceiling;
}
#endif
