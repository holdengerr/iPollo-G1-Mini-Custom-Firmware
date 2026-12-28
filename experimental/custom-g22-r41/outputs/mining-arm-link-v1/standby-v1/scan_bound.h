#ifndef G1_SCAN_BOUND_H
#define G1_SCAN_BOUND_H
#include "tach.h"
/* Parent latches failure. Hold the first end time across duplicate polls.
 * This supplements the independent freshness and fixed scan-count checks. */
struct scan_bound { struct g1_tach first; };
static inline bool scan_accept(struct scan_bound *b,const struct g1_tach *s)
{
    if (!b || !s || s->failed || !s->boot || !s->pid || !s->birth ||
        !s->epoch || !s->floor || s->floor>=s->previous ||
        s->previous>s->checked || s->checked-s->floor>=4000) return false;
    const struct g1_tach *a=&b->first;
    if (a->epoch) {
        if (a->boot!=s->boot || a->pid!=s->pid || a->birth!=s->birth ||
            s->epoch<a->epoch || s->checked<a->checked) return false;
        if (a->epoch==s->epoch) {
            for (int i=0;i<4;i++) if (a->rpm[i]!=s->rpm[i]) return false;
            return a->floor==s->floor && a->previous==s->previous;
        }
        if (s->floor!=a->previous || s->previous<a->checked) return false;
    }
    uint64_t span=s->checked-s->floor+1;
    for (int i=0;i<4;i++) {
        uint32_t r=s->rpm[i];
        if (r<4025 || r>12500 || r%25 || (r/25-1)*1000<160*span) return false;
    }
    b->first=*s;
    return true;
}
#endif
