#ifndef G1_TRACE_HISTORY_H
#define G1_TRACE_HISTORY_H
#include "link.h"

/* Optional foreground trace. Zero once per session. Only the serialized
 * owner may append or copy. Copy into separate caller storage. Never retain
 * an internal pointer or pass a destination inside the history. */
enum { GL_TRACE_ROWS = 32, GL_TRACE_SPAN = 64 };
struct gl_record {
    uint32_t seq, turn, job, id;
    uint8_t event, depth, span;
};
struct gl_history {
    uint32_t sequence, rows;
    struct gl_record ring[GL_TRACE_ROWS];
};

static inline bool gl_record_event(struct gl_history *h, uint32_t turn,
                                   enum gl_event event, uint32_t job,
                                   uint32_t id, uint8_t depth)
{
    if (!h || h->sequence == UINT32_MAX || !job || depth > GL_QUEUE ||
        (unsigned)event >= GL_EVENTS) return false;
    bool full = depth == GL_QUEUE && !id &&
                (event == GL_OBSERVED || event == GL_BLOCKED);
    if (full && h->rows) {
        struct gl_record *r = &h->ring[(h->rows-1) % GL_TRACE_ROWS];
        unsigned n = r->span;
        /* Each pair shares its turn. A skipped turn, a second poll in one
         * turn, or a different job starts a separate physical row. */
        if (r->event == GL_OBSERVED && r->depth == GL_QUEUE && !r->id &&
            r->job == job && n < GL_TRACE_SPAN && turn >= r->turn &&
            turn-r->turn == n/2 && event == ((n & 1u) ? GL_BLOCKED : GL_OBSERVED)) {
            ++r->span;
            ++h->sequence;
            return true;
        }
    }
    h->ring[h->rows % GL_TRACE_ROWS] = (struct gl_record){
        h->sequence+1, turn, job, id, (uint8_t)event, depth, 1
    };
    ++h->rows;
    ++h->sequence;
    return true;
}

/* Zero means no retained events. Account for any missing prefix at the
 * consumer. Never infer the disposition of a result from the gap alone. */
static inline uint32_t gl_oldest(const struct gl_history *h)
{
    if (!h || !h->rows) return 0;
    return h->ring[h->rows <= GL_TRACE_ROWS ? 0 : h->rows % GL_TRACE_ROWS].seq;
}

static inline bool gl_copy_event(const struct gl_history *h, uint32_t seq,
                                 struct gl_record *out)
{
    if (!h || !out || !seq || seq > h->sequence || seq < gl_oldest(h)) return false;
    uint32_t hi = h->rows, lo = hi > GL_TRACE_ROWS ? hi-GL_TRACE_ROWS : 0;
    while (hi-lo > 1) {
        uint32_t mid = lo+(hi-lo)/2;
        if (h->ring[mid % GL_TRACE_ROWS].seq <= seq) lo = mid;
        else hi = mid;
    }
    struct gl_record r = h->ring[lo % GL_TRACE_ROWS];
    uint32_t delta = seq-r.seq;
    if (delta >= r.span) return false;
    r.seq = seq;
    r.span = 1;
    r.turn += delta/2;
    if (delta & 1u) r.event = GL_BLOCKED;
    *out = r;
    return true;
}
#endif
