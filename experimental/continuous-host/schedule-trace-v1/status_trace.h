#ifndef G1_STATUS_TRACE_H
#define G1_STATUS_TRACE_H
#include "schedule_trace.h"

/* Capture the original serial status stamp once, at first observation
 * of STARTED. Another issue cannot intervene on the serialized owner. */
struct status_trace {
    uint64_t stamp[20];
    unsigned count;
};

static inline bool status_note(struct status_trace *r,const struct dispatch_log *l,
                               uint64_t initial,uint64_t status)
{
    if (l->seen>20 || l->seen>l->issued || l->seen<r->count) return false;
    if (l->seen==r->count) return true;
    if (l->seen!=r->count+1) return false;
    const struct dispatch_row *job=&l->row[r->count];
    uint64_t prev=r->count?r->stamp[r->count-1]:initial;
    if (!prev || status<prev || status-prev>=20000 ||
        status<job->issue || status>job->start_seen) return false;
    r->stamp[r->count++]=status;
    return true;
}

static inline bool status_print(FILE *f,const struct status_trace *r,unsigned issued)
{
    if (r->count!=issued || !issued || issued>20 || fprintf(f,"status")<0)
        return false;
    for (unsigned i=0;i<issued;i++)
        if (fprintf(f," %llu",(unsigned long long)r->stamp[i])<0) return false;
    return fputc('\n',f)!=EOF;
}
#endif
