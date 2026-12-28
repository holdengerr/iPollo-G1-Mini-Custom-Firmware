#include <assert.h>
#include "run_budget.h"

int main(void)
{
    struct g1_runs r={0};
    assert(g1_run_event(&r,1,1,1,true));
    assert(g1_run_event(&r,1,1,1,false));
    assert(g1_min_rescues(&r)==1);
    /* Through sequence 4 there was one launch, one poll and two rescues. */
    assert(g1_run_snapshot(&r,1,1,4,2));
    assert(g1_min_rescues(&r)==2);
    assert(g1_run_event(&r,2,1,2,true));
    assert(g1_min_rescues(&r)==2);
    assert(g1_run_event(&r,2,2,1,false));
    assert(g1_min_rescues(&r)==3 && r.mask[1]==3 && !r.mask[2]);
    assert(17+g1_min_rescues(&r)==G1_RUN_CAP);
    assert(!g1_run_snapshot(&r,3,3,4,3));
    assert(!g1_run_snapshot(&r,3,3,4,5));
    assert(!g1_run_snapshot(&r,3,2,UINT32_MAX,UINT32_MAX));
    assert(!g1_run_event(&r,2,2,0,true));
    assert(!g1_run_event(&r,2,3,1,true));
    assert(!g1_run_event(&r,2,2,4,true));
    struct g1_runs gap={0};
    assert(g1_run_snapshot(&gap,2,2,5,2));
    assert(g1_run_event(&gap,3,3,2,true));
    assert(g1_min_rescues(&gap)==5 && gap.mask[3]==2);
    assert(!g1_run_snapshot(&gap,3,3,7,3));
    return 0;
}
