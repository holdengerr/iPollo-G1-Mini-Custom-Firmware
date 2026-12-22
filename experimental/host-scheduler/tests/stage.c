/* Synthetic storage preview controls. The reactor is not driven here. */
#include "controller.h"
#include "stage_d_host_math.h"
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>

#if !defined(SCHEDULER_FIXTURE) || defined(NDEBUG)
#error This file requires an isolated fixture build with assertions
#endif

static struct native_host h, before;
static unsigned session, checks;
static struct pl_ledger *l;
static bool observe(void *ctx,const struct obs_report *o) { (void)ctx; (void)o; return false; }
static void crc(uint8_t *p,size_t n)
{
    uint16_t c=gl_crc(p+2,n-4);
    p[n-2]=c>>8; p[n-1]=c;
}
/* Test-only matcher for two synthetic work seeds and one result. */
bool g1_stage_d_cycle(const uint8_t w[GL_WORK],const uint8_t p[GL_RESULT])
{
    ++checks;
    uint8_t work[GL_WORK]={255,85,0,0,42,[244]=16,[257]=1};
    uint8_t proof[GL_RESULT]={255,85,4,0,7,[180]=0x15,[181]=0x61};
    crc(proof,sizeof proof);
    if (memcmp(p,proof,sizeof proof)) return false;
    for (unsigned i=1;i<=2;++i) {
        work[242]=i;
        crc(work,sizeof work);
        if (!memcmp(w,work,sizeof work)) return true;
    }
    return false;
}
static void launch(unsigned generation,bool clean)
{
    uint8_t job[GL_JOB_SIZE], started[GL_META], status[]={255,85,3,0,0x15,0x61,0,0};
    struct gp_job j={.pool=1,.assignment=1,.height=1,.difficulty=1,.deadline_ms=500,
                     .header={42},.job_id=55,.seed={generation}};
    assert(nh_job(&h,&j,clean,10,job));
    gl_write(started,GL_STARTED,0,session,generation,clean?generation:1,NULL);
    crc(status,sizeof status);
    assert(nh_read(&h,status,sizeof status,10) && nh_read(&h,started,sizeof started,10));
}
static void setup(bool writer)
{
    char path[32];
    snprintf(path,sizeof path,"stage-%u",++session);
    l=pl_open(path,8,true);
    assert(l && (!writer || pl_async(l)));
    assert(nh_open(&h,l,session,0,1000,observe,NULL) && gp_connect(&h.pool,1));
    uint8_t a4[]={255,85,3,0,164,164,191,8};
    assert(nh_read(&h,a4,sizeof a4,1));
    assert(nh_arm(&h,0x4dc10001,2,1000,20,900));
    uint32_t fans[4]={2300,2300,2300,2300};
    assert(nh_health(&h,4,3,4,3,fans,1060,true));
    launch(1,false);
    checks=0;
}
static void add(unsigned gen,unsigned id,bool valid)
{
    uint8_t p[GL_RESULT]={255,85,4,0,valid?7:8}, wire[GL_RESULT_SIZE];
    p[180]=0x15; p[181]=0x61;
    crc(p,sizeof p);
    gl_write(wire,GL_PROOF,0,session,gen,id,p);
    assert(nh_read(&h,wire,sizeof wire,10) && h.count==1);
}
static void preview(bool pending)
{
    memcpy(&before,&h,sizeof h);
    unsigned count=pl_count(l);
    assert(nh_stage(&h,h.serial.now));
    assert(!memcmp(&before,&h,sizeof h) && pl_count(l)==count && pl_inflight(l)==pending);
    assert(!pl_failed(l));
}
static void saved(void)
{
    struct pollfd fd={.fd=pl_wait_fd(l),.events=POLLIN};
    assert(fd.fd>=0 && poll(&fd,1,5000)==1 && (fd.revents&POLLIN));
    assert(pl_collect(l)==GL_OK && pl_inflight(l) && pl_wait_fd(l)<0);
}
static void process(unsigned verdict,uint64_t time)
{
    uint8_t ack[GL_META];
    struct gl_frame f;
    assert(nh_process(&h,time,ack)==GL_OK && !h.count);
    assert(gl_read(ack,sizeof ack,&f) && f.kind==GL_ACK && f.verdict==verdict);
}
int main(void)
{
    for (unsigned mode=0;mode<4;++mode) {
        setup(true); add(1,1,true); preview(true); preview(true);
        assert(checks==1);
        if (mode==1) assert(gp_clean(&h.pool));
        if (mode==2) { gp_disconnect(&h.pool); assert(gp_connect(&h.pool,2)); }
        saved(); preview(true);
        struct pl_record r;
        assert(!pl_count(l) && !pl_get(l,0,&r));
        process(mode?GL_STALE:GL_ADMITTED,mode==3?500:10);
        assert(pl_get(l,0,&r) && r.release==(mode?PL_REVOKED:PL_READY));
        assert(h.host.queued==!mode && h.host.stale==!!mode && !pl_inflight(l));
        if (!mode) {
            assert(checks==2);
            add(1,1,true); preview(false); process(GL_ADMITTED,10);
            add(1,2,true); preview(false); process(GL_DUP,10);
            launch(2,false);
            add(2,3,true); preview(false); /* duplicate in ledger only */
            assert(pl_count(l)==1 && h.host.queued==1);
        }
        assert(!pl_close(l));
    }
    setup(true); add(1,1,false); preview(false);
    process(GL_INVALID,10); assert(h.host.wrong==1 && !pl_count(l)); assert(!pl_close(l));
    setup(true); add(1,1,true); assert(nh_read(&h,NULL,0,500)); preview(false);
    process(GL_STALE,500); assert(h.host.stale==1 && !pl_count(l)); assert(!pl_close(l));
    setup(true); launch(2,true); add(2,1,true); preview(false);
    process(GL_INVALID,10); assert(h.host.ambiguous==1 && !pl_count(l)); assert(!pl_close(l));
    setup(false); add(1,1,true); preview(false);
    assert(!checks && !pl_count(l)); assert(!pl_close(l));
    puts("PASS helper only: fresh, clean, reconnect, expiry, cache replay, two duplicates,"
         " invalid, stale, ambiguous, no writer");
}
