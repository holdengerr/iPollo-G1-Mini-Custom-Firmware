#ifndef G1_RUN_BUDGET_H
#define G1_RUN_BUDGET_H
#include <stdbool.h>
#include <stdint.h>

/* One ordered observation stream per direct trial. Missing reports can
 * make these counts low. They never give permission for an extra RUN. */
enum { G1_RUN_CAP=20, G1_RESCUE_CAP=3 };
struct g1_runs {
    uint8_t high[G1_RUN_CAP+1], mask[G1_RUN_CAP+1];
    unsigned sum, snapshot, generation, later;
    uint32_t through;
};

static inline unsigned g1_min_rescues(const struct g1_runs *r)
{
    unsigned frozen=r->snapshot+r->later;
    return r->sum>frozen ? r->sum : frozen;
}

/* Only for events whose job is the active generation. A queued proof
 * may be sent, cleared or retired under a different generation. */
static inline bool g1_run_event(struct g1_runs *r,unsigned started,
                                unsigned job,unsigned count,bool rescue)
{
    if (!job || job>started || started>G1_RUN_CAP || count>G1_RESCUE_CAP ||
        count<r->high[job] || (rescue && count==r->high[job])) return false;
    if (rescue) r->mask[job]|=(uint8_t)(1u<<(count-1));
    if (job>r->generation) r->later+=count-r->high[job];
    r->sum+=count-r->high[job];
    r->high[job]=(uint8_t)count;
    if (job<r->generation && r->sum-r->later-r->high[r->generation]>r->snapshot)
        return false;
    return g1_min_rescues(r)<=G1_RUN_CAP-started;
}

/* A complete unsaturated snapshot freezes all link callbacks, full
 * cancellation copies and rescue events at one common sequence. The
 * terminal stop cannot appear in a later transmitted snapshot. */
static inline bool g1_run_snapshot(struct g1_runs *r,unsigned started,
        unsigned job,uint32_t through,uint64_t non_rescue)
{
    if (!job || job>started || started>G1_RUN_CAP || job<r->generation ||
        through==UINT32_MAX || through<r->through ||
        non_rescue<job || non_rescue>through) return false;
    unsigned n=through-(uint32_t)non_rescue;
    if (n<g1_min_rescues(r) || n>G1_RESCUE_CAP*job || n>G1_RUN_CAP-started ||
        non_rescue<(uint64_t)r->through-r->snapshot+(job-r->generation) ||
        n<r->sum) return false;
    r->later=0;
    r->snapshot=n;
    r->generation=job;
    r->through=through;
    return true;
}
#endif
