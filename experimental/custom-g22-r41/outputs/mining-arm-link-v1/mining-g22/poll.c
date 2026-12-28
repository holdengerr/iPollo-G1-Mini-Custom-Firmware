#include "cadence.h"

/* No qualified independent board clock is available. Do not substitute
 * Linux RPC age, the old ISR word or another division of this timer. */
__attribute__((noipa))
static bool independent_sample(struct tc_reading *r)
{
    (void)r;
    return false;
}

/* The custom seam masks MIE and replaces the boot vector. Service Timer0
 * synchronously in the existing cadence calls. This is a lower bound on
 * expirations only. Multiple expirations may coalesce into a single bit.
 * No extrapolation based on call count or the witness is permitted. */
bool tc_read(struct tc_reading *r, uint32_t previous)
{
    volatile uint32_t *const mask=(volatile uint32_t *)0x4f00002cu;
    volatile uint32_t *const pending=(volatile uint32_t *)0x4f000054u;
    volatile uint32_t *const ack=(volatile uint32_t *)0x4f000060u;
    if (!independent_sample(r) || !r->reference) return false;
    /* c->tick belongs to this session and is committed by tc_now only
     * after the independent monotonic and skew checks. No implicit input
     * through the output buffer, even when there is no new expiration. */
    r->elapsed_ms=previous;
    uint32_t saved=*mask;
    if (saved!=1u && saved!=9u) return false;
    if (!(*pending & 1u)) return true;
    /* Preserve Timer3 ownership, acknowledge only Timer0 and demand a
     * low pending observation after restoration before taking credit. */
    *mask=saved & ~1u;
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    *ack=1u;
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    *mask=saved;
    __asm__ volatile("fence iorw,iorw" ::: "memory");
    if (*mask!=saved || (*pending & 1u)) return false;
    /* Provisional ratio 880 events per 881 ms (998.865 Hz).
     * Invert the staircase by skipping the last ms in each block.
     * Require a new session before wrap, never rebase the skew guard. */
    uint32_t t=previous;
    if (t>UINT32_MAX-2u) return false;
    r->elapsed_ms=t+1u+(t%881u==879u);
    return true;
}
