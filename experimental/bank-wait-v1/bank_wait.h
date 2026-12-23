#ifndef G1_BANK_WAIT_H
#define G1_BANK_WAIT_H
#include <stdint.h>

/* One boot and one short wait. Preserve rollover without accepting a
 * backwards step within the observed window. No elapsed time authority. */
enum bank_progress { BANK_INVALID, BANK_WAIT, BANK_DONE };

static inline enum bank_progress bank_progress(uint32_t origin, uint32_t now,
                                               uint32_t *prior, uint16_t ticks)
{
    uint32_t elapsed=now-origin;
    if (elapsed>=UINT32_C(0x80000000) || elapsed<*prior) return BANK_INVALID;
    *prior=elapsed;
    return elapsed<ticks ? BANK_WAIT : BANK_DONE;
}
#endif
