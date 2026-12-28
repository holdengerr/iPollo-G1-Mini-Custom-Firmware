#ifndef G1_ACTIVE_TACH_H
#define G1_ACTIVE_TACH_H
#include <stdint.h>
#include <stdbool.h>

/* Use the acquisition floor, never the timestamp of a repeated file read.
 * Reuse the four-second prime window as a conservative active limit. */
enum { G1_ACTIVE_TACH_MS=4000 };
static inline bool g1_recent_tach(uint64_t now,uint64_t floor)
{
    return floor && floor<=now && now-floor<G1_ACTIVE_TACH_MS;
}

static inline uint64_t g1_tach_cap(uint64_t by,uint64_t now,uint64_t floor)
{
    if (!g1_recent_tach(now,floor) || floor>UINT64_MAX-G1_ACTIVE_TACH_MS) return 0;
    uint64_t expires=floor+G1_ACTIVE_TACH_MS;
    return expires<by?expires:by;
}
#endif
