#include "stop_clock.h"
#include <assert.h>
int main(void)
{
    uint64_t end=0;
    assert(g1_stop_by(100,110,&end) && end==6100);
    assert(g1_stop_accept(105,1104,end));
    assert(!g1_stop_accept(105,1105,end));
    assert(!g1_stop_accept(105,106,6106));
    assert(!g1_stop_accept(105,106,106));
    assert(!g1_stop_accept(105,104,end));
    assert(g1_stop_by(100,6099,&end) && end==6100);
    assert(!g1_stop_by(100,6100,&end));
    assert(!g1_stop_by(0,1,&end));
    assert(!g1_stop_by(100,99,&end));
    assert(!g1_stop_by(UINT64_MAX-5000,UINT64_MAX-4999,&end));
    return 0;
}
