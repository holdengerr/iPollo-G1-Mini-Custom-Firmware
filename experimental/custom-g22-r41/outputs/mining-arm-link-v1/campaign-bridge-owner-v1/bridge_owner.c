#define _POSIX_C_SOURCE 200809L
#include "bridge_owner.h"
#include <time.h>

enum { NS_PER_MS=1000000, SETTLE_MS=250, ALARM_MS=2000 };

static bool fail(struct bridge_owner *o)
{
    if (o) o->failed=true;
    return false;
}

/* Keep the actual timestamp even when a call completes too late. Never
 * advance the alarm origin to the time of command acceptance. An integral
 * millisecond end permits settlement only if MORE than 250 ms remain. */
static bool stamp(const struct bridge_owner *o, uint64_t *ns,
                  uint64_t previous, bool need_settlement)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        t.tv_nsec<0 || t.tv_nsec>=1000000000 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-(uint64_t)t.tv_nsec)/1000000000u)
        return false;
    *ns=(uint64_t)t.tv_sec*1000000000u+(uint64_t)t.tv_nsec;
    uint64_t ms=*ns/NS_PER_MS;
    uint64_t reserve=need_settlement ? SETTLE_MS : 0;
    return *ns && *ns>=previous && ms>=o->whole_sample_begin_ms &&
           ms-o->whole_sample_begin_ms<ALARM_MS-reserve &&
           ms<o->absolute_end_ms && o->absolute_end_ms-ms>reserve;
}

bool bo_prepare(struct bridge_owner *o, int fd, uint64_t start, uint64_t end)
{
    if (!o || o->failed || o->bus.phase!=CB_NEW || fd<0 || end<=start)
        return fail(o);
    o->whole_sample_begin_ms=start;
    o->absolute_end_ms=end;
    if (!stamp(o,&o->prepare_begin_ns,0,true)) return fail(o);
    bool ok=cb_prepare(&o->bus,fd);
    if (!stamp(o,&o->prepare_end_ns,o->prepare_begin_ns,true) || !ok)
        return fail(o);
    return true;
}

bool bo_issue(struct bridge_owner *o, uint32_t word)
{
    if (!o || o->failed || o->bus.phase!=CB_CLEAR || !o->prepare_end_ns ||
        !stamp(o,&o->issue_begin_ns,o->prepare_end_ns,true))
        return fail(o);
    bool ok=cb_issue(&o->bus,word);
    if (!stamp(o,&o->issue_end_ns,o->issue_begin_ns,true) || !ok)
        return fail(o);
    return true;
}

bool bo_fetch(struct bridge_owner *o, uint32_t *out)
{
    if (!o || o->failed || !out || o->bus.phase!=CB_ISSUED || !o->issue_end_ns ||
        !stamp(o,&o->fetch_begin_ns,o->issue_end_ns,false) ||
        o->fetch_begin_ns-o->issue_end_ns<SETTLE_MS*NS_PER_MS)
        return fail(o);
    uint32_t data=0;
    bool ok=cb_result(&o->bus,&data);
    if (!stamp(o,&o->fetch_end_ns,o->fetch_begin_ns,false) || !ok)
        return fail(o);
    *out=data;
    return true;
}
