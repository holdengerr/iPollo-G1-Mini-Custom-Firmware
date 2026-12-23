#ifndef G1_SCHEDULE_TRACE_H
#define G1_SCHEDULE_TRACE_H
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

/* One scheduler, one serial owner. Keep the original issue timestamp even
 * if newer notifications replaced scheduler.current before observation. */
struct dispatch_row {
    uint64_t assignment, issue, start_seen;
    uint32_t expiry;
};
struct dispatch_log {
    struct dispatch_row row[20];
    unsigned issued, seen;
};

static inline bool dispatch_note(struct dispatch_log *l,unsigned n,unsigned started,
                                 uint64_t a,uint64_t issue,uint32_t expiry,uint64_t t)
{
    if (n>20 || n<l->issued || n>l->issued+1 || started>n || started<l->seen ||
        started>l->seen+1 || n-started>1) return false;
    if (!n) return true;
    struct dispatch_row *p=&l->row[n-1];
    if (l->issued<n) {
        if (l->seen!=n-1 || !a || !issue || issue>t ||
            (n>1 && (a<p[-1].assignment || issue<p[-1].start_seen))) return false;
        *p=(struct dispatch_row){a,issue,0,expiry};
        l->issued=n;
    } else if (a!=p->assignment || issue!=p->issue || expiry!=p->expiry)
        return false;
    if (started>l->seen) {
        struct dispatch_row *q=&l->row[started-1];
        if (t<q->issue || (started>1 && t<q[-1].start_seen)) return false;
        q->start_seen=t;
        l->seen=started;
    }
    return true;
}

static inline bool dispatch_print(FILE *f,const struct dispatch_log *l,unsigned n,unsigned ms)
{
    if (n!=l->issued || n!=l->seen || n>20 ||
        fprintf(f,"schedule %u %u\n",n,ms)<0) return false;
    for (unsigned i=0;i<n;i++) {
        const struct dispatch_row *p=&l->row[i];
        if (fprintf(f,"issue %u %llu %llu %llu %u\n",i+1,(unsigned long long)p->assignment,
             (unsigned long long)p->issue,(unsigned long long)p->start_seen,p->expiry)<0)
            return false;
    }
    return true;
}
#endif
