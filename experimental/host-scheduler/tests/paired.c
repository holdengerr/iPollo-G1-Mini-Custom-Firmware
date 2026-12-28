/* Local controller fixture only. Two synthetic results, one synthetic job. */
#define _POSIX_C_SOURCE 200809L
#include "controller.h"
#include "stage_d_host_math.h"
#include <assert.h>
#include <errno.h>
#include <poll.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#if !defined(SCHEDULER_FIXTURE) || defined(NDEBUG)
#error Fixture requires assertions and isolated build
#endif

static struct native_host h,before;
static struct pl_ledger *l;
static uint32_t session,capacity;
static char path[40];
static unsigned checks;
static sem_t waiting,permit;
enum { NONE, HOLD, FAIL };
static atomic_int action;

/* Only used to hold or fail an append. No writes to a real target. */
int __real_fsync(int);
int __wrap_fsync(int fd)
{
    int op=atomic_exchange(&action,NONE);
    if (op==FAIL) { errno=EIO; return -1; }
    if (op==HOLD) {
        assert(!sem_post(&waiting));
        while (sem_wait(&permit)) assert(errno==EINTR);
        if (atomic_exchange(&action,NONE)==FAIL) {errno=EIO;return -1;}
    }
    return __real_fsync(fd);
}

static void reached_sync(void)
{
    struct timespec by;
    assert(!clock_gettime(CLOCK_REALTIME,&by));
    by.tv_sec+=5;
    while (sem_timedwait(&waiting,&by)) assert(errno==EINTR);
}


static void crc(uint8_t *p,size_t n)
{
    uint16_t c=gl_crc(p+2,n-4);
    p[n-2]=c>>8; p[n-1]=c;
}

static void proof(uint8_t p[GL_RESULT],uint8_t tag)
{
    memset(p,0,GL_RESULT);
    p[0]=255; p[1]=85; p[2]=4; p[4]=tag;
    p[180]=0x15; p[181]=0x61;
    crc(p,GL_RESULT);
}

/* Exact synthetic matcher only. Check the entire body including the trailer. */
bool g1_stage_d_cycle(const uint8_t w[GL_WORK],const uint8_t p[GL_RESULT])
{
    ++checks;
    uint8_t work[GL_WORK]={255,85,0,0,42,[242]=1,[244]=16,[257]=1};
    uint8_t expected[GL_RESULT];
    crc(work,sizeof work);
    assert(gl_inner(w,GL_WORK) && gl_inner(p,GL_RESULT));
    if (memcmp(w,work,GL_WORK)) return false;
    proof(expected,7);
    if (!memcmp(p,expected,GL_RESULT)) return true;
    proof(expected,20);
    return !memcmp(p,expected,GL_RESULT);
}

static bool observe(void *ctx,const struct obs_report *r)
{
    (void)ctx; (void)r; return false;
}

static void setup(unsigned slots)
{
    capacity=slots;
    snprintf(path,sizeof path,"pair-%u",++session);
    l=pl_open(path,capacity,true);
    assert(l && pl_async(l) && nh_open(&h,l,session,0,1000,observe,NULL));
    assert(gp_connect(&h.pool,1));
    uint8_t a4[]={255,85,3,0,164,164,191,8};
    uint32_t fans[4]={2300,2300,2300,2300};
    assert(nh_read(&h,a4,sizeof a4,1) && nh_arm(&h,0x4dc10001,2,1000,20,900));
    assert(nh_health(&h,4,3,4,3,fans,1060,true));
    uint8_t job[GL_JOB_SIZE], started[GL_META], status[]={255,85,3,0,0x15,0x61,0,0};
    struct gp_job j={.pool=1,.assignment=1,.height=1,.difficulty=1,.deadline_ms=500,
                     .header={42},.job_id=55,.seed={1}};
    assert(nh_job(&h,&j,false,10,job));
    gl_write(started,GL_STARTED,0,session,1,1,NULL);
    crc(status,sizeof status);
    assert(nh_read(&h,status,sizeof status,10) && nh_read(&h,started,sizeof started,10));
    checks=0;
}

static bool offer(unsigned id,unsigned tag)
{
    uint8_t data[GL_RESULT], wire[GL_RESULT_SIZE];
    proof(data,tag);
    gl_write(wire,GL_PROOF,0,session,1,id,data);
    return nh_read(&h,wire,sizeof wire,h.serial.now);
}

static void collect(int rc)
{
    struct pollfd fd={.fd=pl_wait_fd(l),.events=POLLIN};
    assert(fd.fd>=0 && poll(&fd,1,5000)==1 && (fd.revents&POLLIN));
    assert(pl_collect(l)==rc);
    if (rc==GL_OK) assert(pl_wait_fd(l)<0 && pl_inflight(l));
}

static void preview(bool second)
{
    memcpy(&before,&h,sizeof h);
    if (second) assert(nh_stage_next(&h,h.serial.now));
    else
    assert(nh_stage(&h,h.serial.now));
    struct pl_record tmp;
    assert(!memcmp(&before,&h,sizeof h) && !pl_failed(l));
    assert(!pl_count(l) && !pl_get(l,0,&tmp) && !pl_get(l,1,&tmp));
}

static void release(unsigned id,unsigned verdict,unsigned time)
{
    uint8_t ack[GL_META];
    struct gl_frame f;
    unsigned count=h.count;
    assert(count && nh_process(&h,time,ack)==GL_OK && h.count+1u==count);
    assert(gl_read(ack,sizeof ack,&f) && f.kind==GL_ACK && f.verdict==verdict &&
           f.job==1 && f.id==id && f.session==session);
}

static void row(unsigned i,enum pl_release state)
{
    struct pl_record r;
    uint8_t data[GL_RESULT];
    proof(data,i?20:7);
    assert(pl_get(l,i,&r) && r.release==state && r.verdict==GL_ADMITTED);
    assert(r.proof_id==1+i*16 && r.job.session==session && r.job.id==1 &&
           r.job.pool==1 && r.job.assignment==1 && r.job.difficulty==1 &&
           !memcmp(r.proof,data,sizeof data));
}

static void reopen(unsigned count)
{
    assert(!pl_close(l));
    l=pl_open(path,capacity,false);
    assert(l && pl_count(l)==count);
    for (unsigned i=0;i<count;++i) row(i,PL_HISTORICAL);
    struct native_host restored;
    assert(nh_open(&restored,l,session+1000,0,1000,observe,NULL) && restored.pool.cursor==count);
    assert(!pl_close(l));
}

/* Both IDs map to the same fast receipt slot and ledger ID bucket.
 * Both proof payloads have CRC32 modulo 16 equal to 13. */
static void collisions(void)
{
    setup(8);
    assert(offer(1,7) && offer(17,20) && h.count==2);
    preview(false);
    collect(GL_OK);
    preview(true);
    assert(pl_parked(l));
    collect(GL_OK);
    assert(pl_parked(l));
    preview(true);
    assert(checks==2 && pl_wait_fd(l)<0);
    release(1,GL_ADMITTED,11);
    row(0,PL_READY);
    struct pl_record tmp;
    assert(pl_count(l)==1 && !pl_get(l,1,&tmp) && h.host.queued==1);
    release(17,GL_ADMITTED,13);
    row(1,PL_READY);
    assert(pl_count(l)==2 && !pl_inflight(l) && h.host.queued==2 && checks==4);
    assert(offer(33,99));
    release(33,GL_INVALID,14);
    assert(offer(1,7) && offer(17,20));
    release(1,GL_ADMITTED,15);
    release(17,GL_ADMITTED,16);
    assert(pl_count(l)==2 && h.host.queued==2 && h.host.wrong==1 && checks==5);
    reopen(2);
}

static void skipped(void)
{
    for (unsigned mode=0;mode<4;++mode) {
        setup(mode==3?1:8);
        assert(offer(1,7));
        if (mode==0) assert(offer(1,7) && h.count==1 && h.repeated==1);
        else assert(offer(17,mode==1?7:mode==2?99:20) && h.count==2);
        preview(false);
        collect(GL_OK);
        preview(true);
        assert(pl_wait_fd(l)<0 && pl_inflight(l));
        release(1,GL_ADMITTED,11);
        assert(!pl_inflight(l) && pl_count(l)==1);
        if (mode==1) release(17,GL_DUP,12);
        if (mode==2) release(17,GL_INVALID,12);
        if (mode==3) {
            uint8_t ack[GL_META];
            assert(nh_process(&h,12,ack)==GL_ERROR && h.failed && pl_failed(l));
        }
        assert(h.host.queued==1 && h.host.wrong==(mode==2));
        reopen(1);
    }
    setup(8);
    assert(offer(1,7) && !offer(1,20) && h.failed && !pl_inflight(l));
    reopen(0);
}

static void writer_error(void)
{
    setup(8);
    assert(offer(1,7) && offer(17,20));
    atomic_store(&action,FAIL);
    preview(false);
    collect(GL_ERROR);
    uint8_t ack[GL_META];
    assert(pl_failed(l) && nh_process(&h,11,ack)==GL_ERROR && h.failed);
    assert(!h.host.queued && !pl_count(l) && h.count==2);
    assert(!pl_close(l));
}

enum scenario { KEEP, CLEAN, RECONNECT, EXPIRE, BOTH, ERROR_SECOND };
static void successor(enum scenario mode)
{
    setup(8);
    assert(offer(1,7) && offer(17,20));
    atomic_store(&action,HOLD);
    preview(false);
    reached_sync();
    preview(true);
    assert(!pl_parked(l) && checks==1 && pl_wait_fd(l)>=0);
    assert(!sem_post(&permit));
    collect(GL_OK);
    atomic_store(&action,HOLD);
    preview(true);
    reached_sync();
    assert(pl_parked(l) && pl_wait_fd(l)>=0 && checks==2);
    preview(false);
    preview(true);
    assert(checks==2);
    if (mode==BOTH) assert(gp_clean(&h.pool));
    release(1,mode==BOTH?GL_STALE:GL_ADMITTED,11);
    assert(pl_count(l)==1 && !pl_parked(l) && pl_wait_fd(l)>=0 && h.count==1);
    row(0,mode==BOTH?PL_REVOKED:PL_READY);
    uint8_t ack[GL_META];
    assert(nh_process(&h,12,ack)==GL_IDLE && h.count==1 && pl_inflight(l));
    if (mode==CLEAN) assert(gp_clean(&h.pool));
    if (mode==RECONNECT) { gp_disconnect(&h.pool); assert(gp_connect(&h.pool,2)); }
    if (mode==ERROR_SECOND) atomic_store(&action,FAIL);
    assert(!sem_post(&permit));
    if (mode==ERROR_SECOND) {
        collect(GL_ERROR);
        assert(nh_process(&h,13,ack)==GL_ERROR && h.failed && pl_failed(l));
        assert(pl_count(l)==1 && h.count==1 && h.host.queued==1);
        assert(!pl_close(l));
        return;
    }
    collect(GL_OK);
    release(17,mode==KEEP?GL_ADMITTED:GL_STALE,mode==EXPIRE?500:13);
    assert(!pl_parked(l) && !pl_inflight(l) && pl_count(l)==2 && !h.count);
    row(0,mode==BOTH?PL_REVOKED:PL_READY);
    row(1,mode==KEEP?PL_READY:PL_REVOKED);
    unsigned good=mode==BOTH?0:mode==KEEP?2:1;
    assert(h.host.stale==2-good && h.host.queued==good && checks==2+good);
    reopen(2);
}

static int original_checks(void)
{
    assert(!sem_init(&waiting,0,0) && !sem_init(&permit,0,0));
    collisions();
    skipped();
    writer_error();
    puts("PASS collision, displaced receipts, repeats, changed data, duplicate, invalid, full, failed sync");
    for (unsigned i=KEEP;i<=ERROR_SECOND;++i) successor(i);
    puts("PASS blocked head and successor, distinct release, clean, reconnect, expiry, both revoked, successor sync error");
    assert(!sem_destroy(&waiting) && !sem_destroy(&permit));
    return 0;
}

static void ready_successor(bool fail)
{
    setup(8);
    assert(offer(1,7) && offer(17,20));
    preview(false);
    collect(GL_OK);
    if (fail) atomic_store(&action,FAIL);
    preview(true);
    struct pollfd fd={.fd=pl_wait_fd(l),.events=POLLIN};
    assert(fd.fd>=0 && poll(&fd,1,5000)==1 && (fd.revents&POLLIN));
    /* Observe readiness only. Nothing consumes the reply before nh_process. */
    assert(atomic_load(&action)==NONE && !h.failed && !pl_failed(l));
    assert(h.count==2 && !pl_count(l) && pl_parked(l) && checks==2);
    if (fail) {
        uint8_t ack[GL_META],unchanged[GL_META];
        memset(ack,0xa5,sizeof ack);
        memcpy(unchanged,ack,sizeof ack);
        unsigned head=h.head;
        assert(nh_process(&h,11,ack)==GL_ERROR);
        assert(!memcmp(ack,unchanged,sizeof ack) && h.failed && pl_failed(l));
        assert(pl_parked(l) && !pl_count(l) && !h.host.queued && h.count==2 && h.head==head);
        assert(!h.host.link.high_id && !h.pool.pool && checks==2);
        assert(nh_process(&h,12,ack)==GL_ERROR && !memcmp(ack,unchanged,sizeof ack));
        assert(!pl_count(l) && !h.host.queued && h.count==2 && checks==2);
        assert(!pl_close(l));
        puts("v2 failed successor ready: stopped with 0 released rows and 0 ACKs");
        return;
    }
    release(1,GL_ADMITTED,11);
    row(0,PL_READY);
    assert(h.count==1 && h.host.queued==1 && pl_count(l)==1 && !pl_parked(l));
    release(17,GL_ADMITTED,12);
    row(1,PL_READY);
    assert(!h.count && h.host.queued==2 && pl_count(l)==2 && !pl_inflight(l));
    reopen(2);
    puts("PASS successful successor ready: both rows released in order");
}

int main(void)
{
    ready_successor(true);
    ready_successor(false);
    return original_checks();
}
