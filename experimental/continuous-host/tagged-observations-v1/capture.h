#ifndef G1_THERMAL_CAPTURE_H
#define G1_THERMAL_CAPTURE_H

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/* One serial owner. Called at the first evidence observation after each
 * complete parser event. A nested check can precede query publication.
 * Do not correlate with a live query or update any safety timestamp here. */
enum { TEMPERATURE_ROWS = 512 };
struct temperature_point {
    uint64_t preparse, checked;
    uint32_t sampled, sent;
};
struct temperatures {
    struct temperature_point points[TEMPERATURE_ROWS];
    uint32_t count;
    bool failed;
};

static inline bool note_temperature(struct temperatures *log,
    uint32_t seq, uint32_t sampled, uint32_t sent,
    uint64_t preparse, uint64_t checked)
{
    if (log->failed) return false;
    if (seq == log->count) {
        if (!seq) return true;
        const struct temperature_point *last = &log->points[seq-1];
        if (sampled == last->sampled && sent == last->sent &&
            preparse == last->preparse && checked >= last->checked) return true;
    }
    if (seq != log->count+1 || seq > TEMPERATURE_ROWS || !preparse ||
        preparse > checked || sampled > sent || sent >= (1u << 30) ||
        sent-sampled >= 1024 || (sent & 63u) != 1u ||
        (seq == 1 ? sampled != 0 :
         sampled <= log->points[seq-2].sent || preparse < log->points[seq-2].checked)) {
        log->failed = true;
        return false;
    }
    log->points[log->count++] =
        (struct temperature_point){preparse,checked,sampled,sent};
    return true;
}

/* Summary only. Full coverage is required for a normal receipt. */
static inline bool temperature_summary(FILE *out, const struct temperatures *log,
                                       uint32_t received, uint32_t selected)
{
    if (log->failed || log->count > TEMPERATURE_ROWS ||
        fprintf(out,"temps %u %u %u\n",log->count,received,selected)<0)
        return false;
    for (uint32_t i=0; i<log->count; ++i) {
        const struct temperature_point *p=&log->points[i];
        if (fprintf(out,"U %u %u %u %llu %llu\n",i+1,p->sampled,p->sent,
                    (unsigned long long)p->preparse,
                    (unsigned long long)p->checked)<0) return false;
    }
    return !ferror(out) && received == log->count && selected == received;
}
#endif
