#ifndef G1_AWAKE_H
#define G1_AWAKE_H
#include <time.h>
#include <stdint.h>
#include <stdbool.h>

/* Linux BOOTTIME includes accounted sleep. Intersect all feasible offsets
 * rather than accumulating per-turn tolerances. Never extend a lease.
 * A resume veto cannot provide protection while the host is suspended. */
static inline uint64_t awake_sample(struct awake_window *w) {
    struct timespec t;
    int64_t ns[3];
    for (unsigned i=0;i<3;i++) {
        if (clock_gettime(i==1?CLOCK_BOOTTIME:CLOCK_MONOTONIC,&t) ||
            t.tv_sec<0 || (uint64_t)t.tv_sec>(INT64_MAX-999999999)/1000000000 ||
            t.tv_nsec<0 || t.tv_nsec>=1000000000) return 0;
        ns[i]=(int64_t)t.tv_sec*1000000000+t.tv_nsec;
    }
    /* A bracket as wide as the parent's existing sample budget is unusable. */
    if (!ns[0] || ns[0]<w->last || ns[2]<ns[0] || ns[2]-ns[0]>=2000000) return 0;
    int64_t low=ns[1]-ns[2],high=ns[1]-ns[0];
    if (w->last) {
        if (low<w->low) low=w->low;
        if (high>w->high) high=w->high;
    }
    if (low>high) return 0;
    *w=(struct awake_window){low,high,ns[2]};
    return ns[2];
}
#endif
