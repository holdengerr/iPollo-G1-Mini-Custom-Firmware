#ifndef G1_FRESHNESS_H
#define G1_FRESHNESS_H
#include <stdbool.h>
#include <stdint.h>

/* Same Linux CLOCK_MONOTONIC epoch, truncated to ms. Treat the last
 * possible fractional millisecond as spent. Reject a missing origin. */
static inline bool g1_within(uint64_t now, uint64_t origin, uint32_t limit)
{
    return origin && origin<=now && now-origin<limit;
}

/* A replacement cannot cover a lapse of its predecessor. Compare only
 * within one source. Sensor words from different sources need not match. */
static inline bool g1_ram_pair(uint64_t now, uint64_t previous, uint64_t current,
                               uint16_t old_word, uint16_t word)
{
    if (!g1_within(now,previous,1000) || current<previous || current>now ||
        (current==previous && word!=old_word) || !word || word>=0x1951u)
        return false;
    for (unsigned i=0;i<16;i+=4)
        if (((word>>i)&15)>9) return false;
    return true;
}

/* First sequenced sample only. Its conversion follows command three in
 * the paired firmware. A timestamp taken after SEND cannot serve as the
 * lower bound. This cannot certify later unsolicited conversions. */
static inline bool g1_first_bracket(uint64_t arm, uint64_t before_send,
                                     uint64_t arrival, uint64_t checked)
{
    return arm && before_send>arm && before_send<=arrival && arrival<=checked &&
           g1_within(checked,before_send,20);
}
#endif
