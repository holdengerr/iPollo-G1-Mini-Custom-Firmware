#include "status_trace.h"
#include <assert.h>
int main(void)
{
    struct dispatch_log l={0};
    struct status_trace r={0};
    assert(dispatch_note(&l,0,0,0,0,0,1));
    assert(dispatch_note(&l,1,0,2,100,30050,103));
    assert(!dispatch_note(&l,1,0,3,100,30050,104));
    assert(dispatch_note(&l,1,1,2,100,30050,108));
    assert(status_note(&r,&l,1,104));
    assert(dispatch_note(&l,1,1,2,100,30050,200));
    assert(l.row[0].start_seen==108);
    assert(dispatch_note(&l,2,1,2,12100,30050,12102));
    assert(status_note(&r,&l,1,12101) && r.stamp[0]==104);
    assert(!dispatch_print(stdout,&l,2,12000));
    assert(!dispatch_note(&l,3,2,4,12200,42198,12202));
    assert(dispatch_note(&l,2,2,2,12100,30050,12200));
    assert(!status_note(&r,&l,1,12099));
    assert(status_note(&r,&l,1,12150));
    assert(!dispatch_note(&l,3,2,4,12199,42198,12200));
    assert(dispatch_note(&l,3,2,4,12200,42198,12202));
    assert(dispatch_note(&l,3,3,4,12200,42198,12210));
    assert(!dispatch_note(&l,5,5,5,12200,42198,12210));
    assert(dispatch_print(stdout,&l,3,12000));
    assert(!status_note(&r,&l,1,12211));
    assert(status_note(&r,&l,1,12205));
    assert(!status_print(stdout,&r,2));
    assert(status_print(stdout,&r,3));
    return 0;
}
