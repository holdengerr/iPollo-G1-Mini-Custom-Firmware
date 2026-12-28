#ifndef G1_FLIGHT_H
#define G1_FLIGHT_H
#include <stdint.h>

/* One foreground writer. Read only while quiescent or in the same foreground.
 * Each word names a session-local generation and records milestones, not proof
 * identity. A single synchronous result can reach ACK_PENDING per generation.
 * Preserve volatile stores even when no transport has been linked. */
enum {
    FL_DEPTH = 64,
    FL_RUN = 1u, FL_POLL = 2u, FL_PREFIX = 4u, FL_RECHECK = 8u,
    FL_COPIED = 16u, FL_FIFO = 32u, FL_FAILED_TX = 64u, FL_DONE = 128u,
    FL_FAULT = 256u, FL_INITIAL_HIGH = 512u,
    FL_RESCUE = 1024u, FL_RESCUES = 3u * FL_RESCUE,
    FL_GAP = 4096u, FL_READY = FL_POLL | FL_PREFIX | FL_RECHECK
};

struct flight {
    uint32_t record[FL_DEPTH];
    uint32_t latest;
};

static inline void flight_begin(volatile struct flight *f, uint32_t g)
{
    if (!g || g > UINT16_MAX || g <= f->latest) {
        f->latest = UINT32_MAX; /* Require a new session. */
        return;
    }
    f->record[g % FL_DEPTH] = (g << 16) | (g == f->latest + 1 ? 0 : FL_GAP);
    f->latest = g;
}

static inline void flight_note(volatile struct flight *f, uint32_t g, unsigned event)
{
    if (g != f->latest || !g || g > UINT16_MAX) {
        f->latest = UINT32_MAX;
        return;
    }
    volatile uint32_t *slot = &f->record[g % FL_DEPTH];
    uint32_t w = *slot;
    if ((w >> 16) != g) {
        f->latest = UINT32_MAX;
        return;
    }
    if (event == FL_RESCUE) {
        *slot = (w & FL_RESCUES) == FL_RESCUES ? (w | FL_GAP) : w + FL_RESCUE;
        return;
    }
    if ((w & event) || ((event & FL_READY) && ((w & FL_READY) || !(w & FL_RUN))) ||
        ((event & (FL_INITIAL_HIGH | FL_RUN)) && (w & (FL_INITIAL_HIGH | FL_RUN))) ||
        (event == FL_COPIED && !(w & FL_READY)) ||
        ((event & (FL_FIFO | FL_FAILED_TX)) &&
         (!(w & FL_COPIED) || (w & (FL_FIFO | FL_FAILED_TX)))) ||
        (event == FL_DONE && !(w & FL_FIFO)))
        w |= FL_GAP;
    *slot = w | event;
}

/* Zero means unavailable. The current generation is always provisional. */
static inline uint32_t flight_get(const volatile struct flight *f, uint32_t g)
{
    uint32_t latest = f->latest;
    if (!g || latest > UINT16_MAX || g > latest || latest - g >= FL_DEPTH) return 0;
    uint32_t w = f->record[g % FL_DEPTH];
    return (w >> 16) == g ? w : 0;
}

/* Drain only closed generations. Caller owns a session-scoped cursor starting
 * at 1. Commit next only after retaining the record or explicit gap. */
enum flight_status { FL_WAIT, FL_ROW, FL_MISSING, FL_INVALID };
struct flight_read {
    enum flight_status status;
    uint32_t next, word;
};

static inline struct flight_read flight_read_closed(const volatile struct flight *f,
                                                    uint32_t cursor)
{
    const uint32_t last = f->latest;
    if (!cursor || last > UINT16_MAX || cursor > (last ? last : 1))
        return (struct flight_read){FL_INVALID, cursor, 0};
    if (cursor >= last)
        return (struct flight_read){FL_WAIT, cursor, 0};
    if (last - cursor >= FL_DEPTH)
        return (struct flight_read){FL_MISSING, last - FL_DEPTH + 1, 0};
    uint32_t word = flight_get(f, cursor);
    if (!word || (word & FL_GAP))
        return (struct flight_read){FL_MISSING, cursor + 1, word};
    return (struct flight_read){FL_ROW, cursor + 1, word};
}
#endif
