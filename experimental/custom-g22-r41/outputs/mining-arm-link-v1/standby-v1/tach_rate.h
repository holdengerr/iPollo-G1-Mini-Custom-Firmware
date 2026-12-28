#ifndef G1_TACH_RATE_H
#define G1_TACH_RATE_H
#include "tach.h"
/* Diagnostic only. Publication edges are bracketed by latest old read start
 * and first new read end. Exclude the initial carry-in and anchor. */
struct tach_rate {
    uint64_t epoch,first_lo,first_hi,last_lo,last_hi;
    uint32_t rises[4],intervals;
    uint64_t boot,birth;
    uint32_t pid;
};
static inline void tach_rate_update(struct tach_rate *r,const struct g1_tach *t)
{
    if (r->boot!=t->boot || r->birth!=t->birth || r->pid!=t->pid)
        *r=(struct tach_rate){0};
    if (!t->failed && r->epoch && r->epoch==t->epoch) return;
    if (t->failed || !t->epoch || !t->previous || t->previous>t->checked ||
        t->checked-t->previous>=500 || t->checked==UINT64_MAX) {
        *r=(struct tach_rate){0};
        return;
    }
    uint64_t lo=t->previous,hi=t->checked+1; /* ms truncation */
    if (!r->first_lo || t->epoch<r->epoch || lo<=r->last_hi ||
        hi-r->last_lo>=2000) {
        *r=(struct tach_rate){.boot=t->boot,.birth=t->birth,.pid=t->pid,
                              .epoch=t->epoch,.first_lo=lo,.first_hi=hi,
                              .last_lo=lo,.last_hi=hi};
        return;
    }
    if (r->intervals>=60) {
        r->first_lo=r->last_lo;
        r->first_hi=r->last_hi;
        r->intervals=0;
        for (unsigned i=0;i<4;i++) r->rises[i]=0;
    }
    for (unsigned i=0;i<4;i++) r->rises[i]+=t->rpm[i]/25;
    r->last_lo=lo;
    r->last_hi=hi;
    r->epoch=t->epoch;
    r->intervals++;
}
/* Sample from the serialized owner only. Supply the last successful
 * observation deadline and CLOCK_MONOTONIC in ns. No permission follows. */
struct tach_report {
    uint32_t low_millihz[4],high_millihz[4],intervals;
    uint64_t oldest_end_ms,short_ms,long_ms;
};
static inline bool tach_rate_report(const struct tach_rate *r,const struct g1_tach *t,
    bool failed,uint64_t now_ns,uint64_t until_ns,struct tach_report *out)
{
    if (!out) return false;
    *out=(struct tach_report){0};
    uint64_t now=now_ns/1000000;
    if (failed || !r || !t || t->failed || !now || now_ns>=until_ns ||
        !t->boot || !t->pid || !t->birth || !t->epoch || !t->floor ||
        r->boot!=t->boot || r->pid!=t->pid || r->birth!=t->birth ||
        r->epoch!=t->epoch || r->last_lo!=t->previous ||
        t->floor>t->checked || t->checked>now || now-t->checked>1000 ||
        now-t->floor>=4000 || now<r->last_lo || now-r->last_lo>=2000 ||
        !r->intervals || r->intervals>60 || !r->first_lo ||
        r->first_lo>=r->first_hi || r->first_hi>=r->last_lo ||
        r->last_lo>=r->last_hi || r->last_hi-1>t->checked) return false;
    struct tach_report v={.intervals=r->intervals,.oldest_end_ms=r->last_lo,
        .short_ms=r->last_lo-r->first_hi,.long_ms=r->last_hi-r->first_lo};
    for (unsigned i=0;i<4;i++) {
        if (!r->rises[i] || r->rises[i]>500*r->intervals) return false;
        uint64_t scaled=(uint64_t)r->rises[i]*1000000;
        uint64_t high=1+(scaled-1)/v.short_ms;
        if (high>UINT32_MAX) return false;
        v.low_millihz[i]=(uint32_t)(scaled/v.long_ms);
        v.high_millihz[i]=(uint32_t)high;
    }
    *out=v;
    return true;
}
#endif
