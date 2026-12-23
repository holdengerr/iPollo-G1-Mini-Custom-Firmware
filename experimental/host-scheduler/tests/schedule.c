/* Synthetic peers only. No external endpoint or real work. */
#include "peer.inc"
#include "stage_d_host_math.h"
#ifndef SCHEDULER_FIXTURE
#error This file is for isolated tests only
#endif

/* Deterministic test double. Only two exact synthetic pairs are accepted.
 * Never include this translation unit in the library. */
bool g1_stage_d_cycle(const uint8_t w[GL_WORK],const uint8_t p[GL_RESULT])
{
    for (unsigned i=0;i<2;i++)
        if (!memcmp(w+4,works[2*i]+4,238) && !memcmp(p,proofs[i],GL_RESULT))
            return true;
    return false;
}

static uint8_t first[GL_RESULT_SIZE];
static unsigned skipped_ids, sends, hook, seen, checked;
static uint64_t by;
static unsigned launch_probe;
void polled(void)
{
    if (h.pool.pending[0].request || launch_probe) ++checked;
}
static char notice[750];
static size_t notice_len;
static unsigned alt_seed;
static bool make_seed(void *ctx, uint8_t *out)
{
    assert(seed(ctx,out));
    out[7]^=(uint8_t)alt_seed;
    return true;
}

static void begin_stream(void)
{
    start();
#if WRITER
    assert(pl_async(ledger));
#endif
    skipped_ids=sends=hook=seen=alt_seed=checked=0;
    owner.ops.seed=make_seed;
    launched();
    frame_result(proofs[0],first);
    assert(h.host.link.started==1 && h.host.link.cutoff==1);
}

static void message(unsigned gen,bool clean,bool last)
{
    char hex[477];
    seed_idx=2;
    alt_seed=last?0:gen;
    for (unsigned i=0;i<238;++i)
        snprintf(hex+2*i,3,"%02x",works[2][4+i]^((!last && i==110)?gen:0));
    int n=snprintf(notice,sizeof notice,
        "{\"method\":\"job\",\"params\":{\"height\":123,\"job_id\":%u,"
        "\"clean_jobs\":%s,\"difficulty\":5,\"pre_pow\":\"%s\"}}\n",
        40+gen,clean?"true":"false",hex);
    assert(n>0 && (size_t)n<sizeof notice);
    notice_len=(size_t)n;
}

static void launched_next(unsigned gen,bool clean)
{
    uint8_t status[26];
    struct gl_frame f;
    assert(read(uout[0],job,sizeof job)==sizeof job);
    assert(gl_read(job,sizeof job,&f) && f.job==gen && f.id==(clean?gen:1));
    confirm_job(job,status);
    hardware_empty();
    feed(uin[1],status,sizeof status);
    turn();
    assert(h.host.link.started==gen && !g.serial.awaiting_start);
}
static void jobs(unsigned n,bool clean,bool timer)
{
    uint64_t end=sch.end_ms;
    for(unsigned j=2;j<=n;++j) {
        if (timer && (!clean || j!=n)) {
            seed_idx=0;
            alt_seed=j;
            sch.refresh_ms=12;
            assert(sample.frame.now<sch.issued_ms+12);
            advance((unsigned)(sch.issued_ms+11-sample.frame.now));
            turn();
            sch.refresh_ms=0;
            assert(sch.end_ms==end && sch.current.assignment==1);
        } else {
            message(j,clean && j==n,j==n);
            feed(pool[1],notice,14);
            turn();
            assert(owner.used==14 && owner.stats.jobs==j-1);
            feed(pool[1],notice+14,notice_len-14);
            turn();
        }
        launched_next(j,clean && j==n);
    }
    assert(owner.stats.jobs==n);
}
static void settle_storage(void)
{
#if WRITER
    if (pl_inflight(ledger)) {
        struct pollfd fd={.fd=pl_wait_fd(ledger),.events=POLLIN};
        assert(fd.fd>=0 && poll(&fd,1,5000)==1 && (fd.revents&POLLIN));
        turn();
        assert(!pl_inflight(ledger));
    }
#endif
}

static void queue_first(void)
{
    feed(uin[1],first,101);
    turn();
    assert(!pl_count(ledger) && h.serial.used==101);
    feed(uin[1],first+101,sizeof first-101);
    turn();
    settle_storage();
    uint8_t ack[GL_META];
    assert(read(uout[0],ack,sizeof ack)==sizeof ack);
    assert(ack[2]==GL_ACK && ack[3]==GL_ADMITTED && pl_count(ledger)==1);
    assert(owner.stats.acks==1);
}

static void response(unsigned gen,unsigned id,unsigned verdict)
{
    settle_storage();
    uint8_t ack[GL_META];
    struct gl_frame f;
    assert(read(uout[0],ack,sizeof ack)==sizeof ack);
    assert(gl_read(ack,sizeof ack,&f) && f.kind==GL_ACK && f.job==gen &&
           f.id==id && f.verdict==verdict && f.session==sample.session);
    hardware_empty();
    turn();
}
static void collect(unsigned gen,unsigned id,unsigned difficulty)
{
    char buf[GP_LINE]={0},token[48],reply_line[90];
    ssize_t n=read(pool[1],buf,sizeof buf-1);
    assert(n>0 && buf[n-1]=='\n' && !memchr(buf,'\n',n-1));
    snprintf(token,sizeof token,"\"job_id\":%u}",40+gen);
    assert(strstr(buf,token));
    unsigned request=1000+sends+skipped_ids;
    snprintf(token,sizeof token,"\"id\":\"%u\"",request);
    assert(strstr(buf,token));
    unsigned matches=0;
    for(unsigned i=0;i<GP_PENDING;++i) {
        struct gp_receipt *r=&h.pool.pending[i];
        if (r->request!=request) continue;
        assert(r->pool==sch.connection && r->job==gen && r->job_id==40+gen &&
               r->proof==id && r->difficulty==difficulty && r->session==sample.session);
        ++matches;
    }
    assert(matches==1);
    assert(strstr(buf,"\"method\":\"submit\""));
    uint64_t before=h.pool.accepted_work;
    int len=snprintf(reply_line,sizeof reply_line,"{\"id\":\"%u\",\"result\":\"ok\"}\n",request);
    feed(pool[1],reply_line,len);
    turn();
    assert(h.pool.accepted==++sends && h.pool.accepted_work==before+difficulty);
}
static void switch_pool(unsigned gen)
{
    int fresh[2];
    feed(pool[1],"{",1);
    turn();
    assert(owner.used==1);
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,fresh));
    assert(nr_reconnect(&owner,fresh[0],78) && !h.host.height && !owner.used);
    assert(!close(pool[0]) && !close(pool[1]));
    pool[0]=fresh[0]; pool[1]=fresh[1];
    login();
    message(gen,true,true);
    feed(pool[1],notice,notice_len);
    turn();
    launched_next(gen,true);
    assert(owner.stats.discarded_partial==1 && owner.stats.reconnects==1);
}
static void delayed(unsigned n,bool clean,bool timer,bool queued)
{
    begin_stream();
    unsigned pending=0;
    if (queued) {
        pending=(unsigned)fill(pool[0]);
        queue_first();
        hardware_empty();
        turn();
        assert(!h.pool.cursor && !owner.stats.submits);
    }
    jobs(n,clean,timer);
    bool evicted=n>AD_JOBS;
    if (queued) {
        clear_filler(pool[1],pending);
        turn();
        assert(owner.stats.suppressed==(unsigned)(evicted||clean));
    } else {
        feed(uin[1],first,sizeof first);
        if (evicted) {
            advance(1);
            assert(!nr_once(&owner,0) && owner.fault==NR_PROTOCOL && h.failed);
            would_block(uout[0]); would_block(pool[1]);
            printf("delayed jobs=%u clean=%u timer=%u stop before ACK\n",n,clean,timer);
            finish();
            return;
        }
        turn();
        response(1,1,clean?GL_STALE:GL_ADMITTED);
    }
    if (!clean && !evicted) collect(1,1,3);
    else would_block(pool[1]);
    if (!evicted) {
        feed(uin[1],first,sizeof first);
        turn();
        response(1,1,clean&&!queued?GL_STALE:GL_ADMITTED);
        would_block(pool[1]);
    }
    assert(pl_count(ledger)==(unsigned)(queued || !clean));
    if (!clean && timer && !evicted && !queued) {
        switch_pool(n+1);
        uint8_t second[GL_RESULT_SIZE],data[GL_RESULT];
        memcpy(data,proofs[1],sizeof data);
        data[180]=0x15; data[181]=0x61;
        set_crc(data,sizeof data);
        gl_write(second,GL_PROOF,0,sample.session,n+1,2,data);
        feed(uin[1],second,sizeof second);
        turn();
        response(n+1,2,GL_ADMITTED);
        collect(n+1,2,5);
        assert(h.pool.accepted_work==8 && !h.pool.unknown);
    }
    assert(!h.failed && owner.stats.submits==sends && tg_ready(&g));
    printf("jobs=%u clean=%u timer=%u queued=%u submits=%u weight=%llu\n",n,clean,timer,
           queued,sends,(unsigned long long)h.pool.accepted_work);
    finish();
}

static bool inject(void *ctx,struct tg_sample *out)
{
    if (checked && ++seen==1 && hook)
        feed(pool[1],notice,(hook&1)?14:notice_len);
    return observe(ctx,out);
}

static void race(unsigned which)
{
    begin_stream();
    size_t n=fill(pool[0]);
    queue_first();
    assert(!h.pool.cursor);
    clear_filler(pool[1],n);
    bool clean=which<3;
    message(2,clean,true);
    hook=which;
    g.evidence=inject;
    uint64_t deadline=owner.pool_by;
    bool ok=nr_once(&owner,0);
    assert(checked && seen && ok);
    g.evidence=observe;
    if (!which) {
        char buf[GP_LINE]={0};
        assert(owner.stats.submits==1);
        assert(read(pool[1],buf,sizeof buf-1)>0 && strstr(buf,"\"job_id\":41}"));
        printf("race=%u immediate=1\n",which);
    } else {
        assert(!owner.stats.submits && !h.pool.cursor && !h.pool.unknown);
        assert(h.pool.next_id==1001 && !h.pool.pending[0].request);
        assert(deadline && owner.pool_by==deadline);
        would_block(pool[1]);
        hardware_empty();
        if (which&1) {
            turn();
            assert(owner.used==14 && !h.pool.cursor && owner.pool_by==deadline);
            would_block(pool[1]);
            feed(pool[1],notice+14,notice_len-14);
        }
        turn();
        launched_next(2,clean);
        skipped_ids=1;
        if (!clean) collect(1,1,3);
        else would_block(pool[1]);
        assert(owner.stats.suppressed==clean && h.pool.cursor==1 && !h.pool.unknown);
        printf("race=%u immediate=0 rechecked=%u suppressed=%u\n",which,sends,clean);
    }
    finish();
}
#include "faults.inc"
int main(void)
{
    assert(signal(SIGPIPE,SIG_IGN)!=SIG_ERR);
    synthetic();
    for (unsigned i=0;i<2;++i) {
        uint8_t *p=proofs[i];
        p[0]=0xff; p[1]=0x55; p[2]=4; p[4]=i+1;
        p[180]=0x15; p[181]=0x61;
        set_crc(p,GL_RESULT);
    }
    faults();
    repeated_defer();
    for(unsigned i=0;i<5;++i) race(i);
    for(unsigned n=16;n<=17;++n)
        for(unsigned k=0;k<8;++k) delayed(n,k&1,k&2,k&4);
    return 0;
}
