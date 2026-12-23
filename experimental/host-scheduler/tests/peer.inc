#define _GNU_SOURCE
#include "reactor.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#include <poll.h>
#include "thermal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct nr owner;
#define g owner.gate
static struct native_host h;
static struct scheduler sch;
static struct pl_ledger *ledger;
static struct tg_sample sample;
static uint8_t job[GL_JOB_SIZE],a[24],b[24];
static unsigned iterations,written;
static const struct sv_event tick={.kind=SV_TICK};
static const uint32_t lo=0x23040000,hi=0x24040000;

static bool observe(void *ctx,struct tg_sample *out)
{
    assert(ctx==&sample);
    *out=sample;
    return true;
}

static struct obs_report observed;
static bool record(void *ctx,const struct obs_report *r)
{
    (void)ctx;
    observed=*r;
    return true;
}

static bool begin(unsigned bound,unsigned status_gap)
{
    ++iterations;
    g=(struct tg){0};
    sample=(struct tg_sample){.frame={.boot=22,.owner=44,.now=100,.tach=100,.watchdog=100,
        .thermal=100,.flags=SV_GUARDS|SV_COLD|SV_UART_EMPTY,.rpm={2500,2500,2550,2525},
        .free_kib=9500,.sensor1=0x1566,.mailbox_idle=true},
        .session=8421221,.reference=7,.bound_ms=bound};
    written=0;
    assert(nh_open(&h,ledger,sample.session,100,status_gap,record,NULL));
    assert(sc_init(&sch,&h,30000,0) && sc_begin(&sch,77));
    return tg_begin(&g,&h,observe,&sample,10000,60100,20);
}

static void advance(unsigned n)
{
    struct sv_frame *f=&sample.frame;
    f->now+=n;
    f->tach=f->watchdog=f->now;
    if(!g.supervisor.arm) f->thermal=f->now;
}

static bool request(uint32_t baseline)
{
    sample.frame.bridge_seq++;
    sample.frame.mailbox_idle=false;
    return tg_step(&g,(struct sv_event){.kind=SV_REQUEST,.word=0xc0018b02,
        .baseline=baseline,.clear_verified=true});
}

static bool reply(unsigned dt,uint32_t mv)
{
    advance(dt);
    sample.frame.mailbox_idle=true;
    return tg_step(&g,(struct sv_event){.kind=SV_REPLY,.word=mv});
}

static bool read_uart(const uint8_t *p,size_t n)
{
    return tg_step(&g,(struct sv_event){.kind=SV_RX,.bytes=p,.n=n});
}

static void post(unsigned gap)
{
    assert(begin(20,gap));
    assert(request(0) && reply(250,lo));
    for(int i=0;i<5;++i) { advance(1000); assert(tg_step(&g,tick)); }
    assert(request(lo) && reply(250,hi));
    uint8_t tx[]={255,85,2,0,164,164,201,188},rx[]={255,85,3,0,164,164,191,8};
    advance(1);
    assert(tg_step(&g,(struct sv_event){.kind=SV_A4_TX,.bytes=tx,.n=8}));
    advance(1);
    assert(read_uart(rx,sizeof rx));
    advance(1);
    assert(tg_step(&g,(struct sv_event){.kind=SV_WITNESS,.word=0x4dc10001}));
    assert(g.supervisor.phase==SV_POST && !h.checked && !tg_ready(&g));
    advance(1);
    sample.frame.thermal=sample.frame.now;
    assert(request(hi));
}


static uint8_t works[3][GL_WORK],proofs[2][GL_RESULT];
static int uin[2],uout[2],pool[2];
static struct nr_receipt receipt;
static unsigned seed_idx;
static const char prefix[]="case";

static int empty(void *ctx,struct nr_receipt *out)
{
    (void)ctx;
    if (!receipt.frame) return 0;
    *out=receipt;
    receipt.frame=0;
    return 1;
}

static bool seed(void *ctx,uint8_t *out)
{
    (void)ctx;
    assert(seed_idx<3);
    memcpy(out,works[seed_idx]+242,8);
    return true;
}

/* A framed peer in memory. It exercises the host only. */
static void set_crc(uint8_t *p,size_t n)
{
    const uint16_t crc=gl_crc(p+2,n-4);
    p[n-2]=(uint8_t)(crc>>8);
    p[n-1]=(uint8_t)crc;
}

static void word(uint8_t *p,uint32_t u)
{
    for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(u>>(24-8*i));
}

static void temperature(uint8_t p[24],uint32_t seq,uint32_t capture,uint32_t sent)
{
    word(p,0xd5770101);
    word(p+4,sample.session);
    word(p+8,seq);
    word(p+12,capture);
    word(p+16,sent);
    p[20]=0x16;
    p[21]=0x14;
    set_crc(p,24);
}

static void confirm_job(const uint8_t *wire,uint8_t status[26])
{
    struct gl_frame f;
    assert(gl_read(wire,GL_JOB_SIZE,&f) && f.kind==GL_JOB && f.session==sample.session);
    memcpy(status,(uint8_t[]){0xff,0x55,3,0,0x15,0x61},6);
    set_crc(status,8);
    gl_write(status+8,GL_STARTED,0,f.session,f.job,f.id,NULL);
}

static void frame_result(const uint8_t *saved,uint8_t *out)
{
    struct gl_frame f;
    uint8_t data[GL_RESULT];
    assert(gl_inner(saved,GL_RESULT));
    assert(gl_read(job,GL_JOB_SIZE,&f) && f.kind==GL_JOB);
    memcpy(data,saved,sizeof data);
    /* Match the simulated peer's status. Leave nonce and edge bytes intact. */
    data[180]=0x15;
    data[181]=0x61;
    set_crc(data,sizeof data);
    gl_write(out,GL_PROOF,0,f.session,f.job,1,data);
}

static void start(void)
{
    char path[64];
    snprintf(path,sizeof path,"%s-%u",prefix,iterations);
    ledger=pl_open(path,16,true);
    assert(ledger);
    owner=(struct nr){0};
    receipt=(struct nr_receipt){0};
    seed_idx=0;
    post(20000);
    temperature(a,1,0,1);
    temperature(b,2,65535,65537);
    advance(4);
    assert(read_uart(a,24) && reply(246,lo));
    advance(200);
    assert(read_uart(b,24) && tg_ready(&g));
    assert(!pipe2(uin,O_CLOEXEC|O_NONBLOCK) && !pipe2(uout,O_CLOEXEC|O_NONBLOCK));
    assert(!socketpair(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0,pool));
    struct nr_ops ops={.empty=empty,.seed=seed,.write_ms=300,.line_ms=100,
        .login_ms=500,.reply_ms=800,.ack_ms=300,.rail_ms=251};
    assert(nr_attach(&owner,&sch,uin[0],uout[1],pool[0],&ops));
}

static void finish(void)
{
    for(unsigned i=0;i<2;i++) {
        assert(!close(uin[i]) && !close(uout[i]));
        if(pool[i]>=0) assert(!close(pool[i]));
    }
    assert(!pl_close(ledger));
}

static void turn(void)
{
    advance(1);
    assert(nr_once(&owner,0) && !owner.fault);
}

static void feed(int fd,const void *p,size_t n)
{
    assert(write(fd,p,n)==(ssize_t)n);
}

static void would_block(int fd)
{
    uint8_t data;
    assert(read(fd,&data,1)<0 && errno==EAGAIN);
}

static size_t fill(int fd)
{
    char junk[4096]={0};
    size_t n=0;
    for(;;) {
        ssize_t rc=write(fd,junk,sizeof junk);
        if(rc<0) { assert(errno==EAGAIN && n); return n; }
        assert(rc>0 && n<(1u<<22));
        n+=(size_t)rc;
    }
}

static void clear_filler(int fd,size_t n)
{
    char buf[4096];
    while(n) {
        ssize_t rc=read(fd,buf,n<sizeof buf?n:sizeof buf);
        assert(rc>0);
        n-=(size_t)rc;
    }
}

static void login(void)
{
    const char answer[]="{\"id\":\"1\",\"result\":\"ok\"}\r\n";
    feed(pool[1],answer,7);
    turn();
    assert(owner.used==7 && !sch.authenticated);
    feed(pool[1],answer+7,sizeof answer-8);
    turn();
    char line[128]={0};
    assert(read(pool[1],line,sizeof line-1)>0 && strstr(line,"getjobtemplate"));
    assert(strstr(line,"\"params\":null"));
    assert(sch.authenticated && !owner.used);
}

static void notify(unsigned id,unsigned index)
{
    char line[750],hex[477];
    seed_idx=index;
    for(unsigned i=0;i<238;i++) snprintf(hex+2*i,3,"%02x",works[index][i+4]);
    int n=snprintf(line,sizeof line,
        "{\"method\":\"job\",\"params\":{\"height\":123,\"job_id\":%u,"
        "\"clean_jobs\":false,\"difficulty\":3,\"pre_pow\":\"%s\"}}\n",id,hex);
    assert(n>0 && n<(int)sizeof line);
    feed(pool[1],line,14);
    turn();
    assert(owner.used==14);
    feed(pool[1],line+14,n-14);
    turn();
}

static void hardware_empty(void)
{
    receipt=(struct nr_receipt){.session=sample.session,.frame=owner.frame,
                               .observed_ms=sample.frame.now};
}

static void get_job(unsigned index)
{
    assert(read(uout[0],job,sizeof job)==sizeof job);
    assert(!memcmp(job+16,works[index],GL_WORK) && owner.drain_by);
}

static void launched(void)
{
    login();
    notify(41,0);
    get_job(0);
    uint8_t status[26];
    confirm_job(job,status);
    feed(uin[1],status,4);
    turn();
    assert(h.serial.used==4 && g.serial.draining && g.serial.awaiting_start==1);
    hardware_empty();
    feed(uin[1],status+4,4);
    turn();
    assert(h.serial.pending==1 && !g.serial.draining && g.serial.awaiting_start==1);
    feed(uin[1],status+8,18);
    turn();
    assert(h.serial.last_started==1 && !g.serial.awaiting_start);
}

static void synthetic(void)
{
    for(unsigned j=0;j<3;j++) {
        uint8_t *w=works[j];
        w[0]=0xff;
        w[1]=0x55;
        w[4]=(uint8_t)(10+j);
        w[242]=(uint8_t)(j+1);
        w[244]=0x10;
        w[257]=1;
        set_crc(w,GL_WORK);
    }
}
