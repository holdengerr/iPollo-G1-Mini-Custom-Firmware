#ifndef G1_TAGGED_OBSERVATIONS_H
#define G1_TAGGED_OBSERVATIONS_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* One serial owner. All times are floored CLOCK_MONOTONIC milliseconds.
 * At most 151 regular 400 ms opportunities in 60 seconds, with headroom.
 * Only append AFTER the validated response callback. Never authorizes work. */
enum { G1_TAG_CAP = 192, G1_TAG_MS = 20 };
struct g1_tag {
    uint64_t request, preparse, checked;
    uint32_t sequence, turn;
};
struct g1_tags {
    struct g1_tag row[G1_TAG_CAP];
    uint32_t count;
    bool failed;
};

static inline bool g1_tag_append(struct g1_tags *log, uint32_t id,
                                  struct g1_tag v)
{
    if (!log || log->failed) return false;
    if (log->count >= G1_TAG_CAP || id != log->count + 1 ||
        !v.sequence || !v.request || v.preparse < v.request ||
        v.checked < v.preparse || v.checked - v.request >= G1_TAG_MS ||
        (log->count && (v.request < log->row[log->count-1].checked ||
                        v.sequence <= log->row[log->count-1].sequence))) {
        log->failed = true;
        return false;
    }
    log->row[log->count++] = v;
    return true;
}

/* Write only during evidence export after service. Surrounding receipt
 * supplies session, final count, maximum age, digest and completion state. */
static inline bool g1_tag_export(FILE *out, const struct g1_tags *log)
{
    if (!out || !log || log->count > G1_TAG_CAP) return false;
    for (uint32_t i = 0; i < log->count; ++i) {
        const struct g1_tag *t = &log->row[i];
        if (fprintf(out, "Q %u %u %u %llu %llu %llu\n",
                    (unsigned)i+1, (unsigned)t->sequence, (unsigned)t->turn,
                    (unsigned long long)t->request, (unsigned long long)t->preparse,
                    (unsigned long long)t->checked) < 0) return false;
    }
    return !log->failed && !ferror(out);
}
#endif
