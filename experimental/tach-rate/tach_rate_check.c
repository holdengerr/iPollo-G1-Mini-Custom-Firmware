#include "tach_rate.h"
#ifdef NDEBUG
#error "Replay requires assertions"
#endif
#include <assert.h>
#include <stdio.h>
#include <inttypes.h>
int main(void)
{
    struct tach_rate r={0};
    char line[192];
    unsigned count=0;
    struct g1_tach last={0};
    while (fgets(line,sizeof line,stdin) && line[0]=='P') {
        struct g1_tach t={.pid=2,.birth=5,.boot=7,.floor=r.last_lo};
        uint64_t a,b;
        assert(sscanf(line,"P %"SCNu64" %"SCNu64" %"SCNu64" %u %u %u %u",
            &a,&b,&t.epoch,t.rpm,t.rpm+1,t.rpm+2,t.rpm+3)==7);
        t.previous=a/1000000;
        t.checked=b/1000000;
        for (int i=0;i<4;i++) t.rpm[i]*=25;
        tach_rate_update(&r,&t);
        last=t;
        t.checked+=250;
        tach_rate_update(&r,&t);
        count++;
    }
    assert(count==57 && r.intervals==55);
    assert(r.rises[0]==10029 && r.rises[1]==9794 && r.rises[2]==9904 && r.rises[3]==9857);
    assert(r.last_lo-r.first_hi==58872 && r.last_hi-r.first_lo==59375);
    struct tach_report v;
    uint64_t now=last.checked*1000000,cap=now+10000000;
    assert(tach_rate_report(&r,&last,false,now,cap,&v));
    const uint32_t lo[]={168909,164951,166804,166012},hi[]={170353,166361,168230,167432};
    for (unsigned i=0;i<4;i++) {
        assert(v.low_millihz[i]==lo[i] && v.high_millihz[i]==hi[i]);
        printf("%u %u %u\n",i+1,v.low_millihz[i],v.high_millihz[i]);
    }
    assert(!tach_rate_report(&r,&last,true,now,cap,&v) && !v.intervals);
    assert(!tach_rate_report(&r,&last,false,cap,cap,&v));
    struct tach_rate touching=r;
    touching.first_hi=r.last_lo;
    assert(!tach_rate_report(&touching,&last,false,now,cap,&v));
    struct tach_rate rollover=r;
    struct g1_tach next=last;
    for (unsigned i=0;i<6;i++) {
        next.floor=next.previous;
        next.previous+=1050;
        next.checked+=1050;
        next.epoch++;
        tach_rate_update(&rollover,&next);
    }
    assert(rollover.intervals==1 && rollover.rises[0]==next.rpm[0]/25);
    assert(tach_rate_report(&rollover,&next,false,next.checked*1000000,UINT64_MAX,&v));
    struct g1_tach changed=last;
    changed.birth++;
    assert(!tach_rate_report(&r,&changed,false,now,cap,&v));
    last.checked=r.last_lo+2000;
    tach_rate_update(&r,&last);
    assert(!tach_rate_report(&r,&last,false,last.checked*1000000,UINT64_MAX,&v));
    assert(!v.intervals && !v.high_millihz[0]);
    struct g1_tach gap={.boot=7,.pid=2,.birth=5,.epoch=r.epoch+3,.previous=r.last_hi+3000,.checked=r.last_hi+3250};
    tach_rate_update(&r,&gap);
    assert(!r.intervals && !r.rises[0]);
    gap.failed=true;
    tach_rate_update(&r,&gap);
    assert(!r.first_lo);
    puts("55 observed intervals, duplicate reads excluded, gap and failure reset");
}
