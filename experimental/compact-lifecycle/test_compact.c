#include "compact.h"

#ifdef CL_TX_ONLY
#define CHECK(x) do { if (!(x)) return 1; } while (0)
static bool sink(const uint8_t *p)
{
    register int fd __asm__("a0")=1;
    register const uint8_t *buf __asm__("a1")=p;
    register int n __asm__("a2")=CL_BYTES;
    register int call __asm__("a7")=64;
    __asm__ volatile("ecall":"+r"(fd):"r"(buf),"r"(n),"r"(call):"memory");
    return fd==CL_BYTES;
}
/* Separate stack scope for the bounded diagnostic frame. The test endpoint
 * is a local stdout pipe. The 80-byte mailbox lives across foreground calls. */
static struct cl_mail m;
static bool __attribute__((noinline)) drain(uint32_t session)
{
    uint8_t frame[CL_BYTES];
    return cl_take(&m,session,frame) && sink(frame);
}
#else
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"%d: %s\n",__LINE__,#x);return 1; } } while (0)
static bool sink(const uint8_t *p) { return fwrite(p,1,CL_BYTES,stdout)==CL_BYTES; }
#endif

static int replay(void)
{
    uint32_t session=0x12345600;
#define s m.active
#ifdef CL_TX_ONLY
#define START() do { ++session; CHECK(cl_init(&m,0)); } while (0)
#define SEND(reason) do { CHECK(cl_capture(&m,reason)==CL_STORED); \
    CHECK(drain(session)); } while (0)
#else
    struct cl_mail m;
    uint8_t wire[CL_BYTES];
    struct cl_reader reader;
#define r reader.last
#define START() do { ++session; CHECK(cl_init(&m,0)); CHECK(cl_begin(&reader,session,0)); } while (0)
#define SEND(reason) do { CHECK(cl_capture(&m,reason)==CL_STORED); \
    CHECK(cl_take(&m,session,wire)); CHECK(sink(wire)); \
    CHECK(cl_read(&reader,wire,sizeof wire)==((reason)==LL_OPEN?CL_OPEN:CL_CLOSED)); } while (0)
#endif
    START();
    ll_poll(&s,0);
    ll_poll(&s,1);
    ll_poll(&s,1);
    ll_extract(&s,LL_UNKNOWN);
    CHECK(ll_enqueue(&s,0));
    ll_tx_start(&s,0);
    ll_tx_done(&s,0);
    SEND(LL_OPEN);
    ll_poll(&s,1);
    ll_extract(&s,0);
    CHECK(ll_enqueue(&s,1));
    ll_tx_start(&s,0);
    ll_tx_done(&s,0);
    ll_retire(&s,0);
    SEND(LL_WORK);
#ifndef CL_TX_ONLY
    CHECK(r.origin_unknown==1 && r.positive==3 && r.extracted==2 && r.enqueued==2);
    CHECK(r.first_tx==1 && r.retries==1 && r.ack_sent==1 && r.clear_unsent==1);
#endif
    ll_poll(&s,1);
    ll_extract(&s,0);
    CHECK(ll_enqueue(&s,0));
    ll_retire(&s,0);
    SEND(LL_REBUILD);
#ifndef CL_TX_ONLY
    CHECK(r.generation==1 && r.origin_other==1 && r.ack_unsent==1);
#endif
    SEND(LL_MODE);
    SEND(LL_WORK);
#undef s
#undef r
#undef SEND
#undef START
    return 0;
}

#ifdef CL_TX_ONLY
void _start(void)
{
    register int result __asm__("a0")=replay();
    register int call __asm__("a7")=93;
    __asm__ volatile("ecall"::"r"(result),"r"(call):"memory");
    __builtin_unreachable();
}
#else
static bool push(struct cl_mail *m,unsigned i)
{
    ll_poll(&m->active,1);
    ll_extract(&m->active,LL_UNKNOWN);
    return ll_enqueue(&m->active,i)!=0;
}

static int test(void)
{
    struct cl_mail m;
    struct cl_reader d;
    uint8_t p[CL_BYTES],prior[CL_BYTES];
    CHECK(cl_init(&m,9) && cl_begin(&d,0x87654321,9));
    CHECK(!cl_take(&m,d.session,p));
    ll_poll(&m.active,1);
    CHECK(push(&m,0));
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED);
    ll_tx_start(&m.active,0);
    ll_tx_done(&m.active,0);
    CHECK(!cl_take(&m,0,p));
    CHECK(cl_take(&m,d.session,p) && !cl_take(&m,d.session,p));
    for (unsigned i=0;i<sizeof p;i++) {
        p[i]^=1;
        CHECK(cl_read(&d,p,sizeof p)==CL_INVALID && !d.last.serial);
        p[i]^=1;
    }
    CHECK(cl_read(&d,p,sizeof p-1)==CL_INVALID);
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN && !d.last.first_tx);
    CHECK(cl_read(&d,p,sizeof p)==CL_REPEAT && d.repeated==1 && !d.missing);
    memcpy(prior,p,sizeof p);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN && d.last.first_tx==1);
    CHECK(cl_read(&d,prior,sizeof prior)==CL_INVALID);
    CHECK(cl_capture(&m,LL_REBUILD)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_REBUILD].segments==1);
    CHECK(d.reason[LL_REBUILD].positive==2 && d.reason[LL_REBUILD].extracted==1);
    CHECK(d.reason[LL_REBUILD].clear_sent==1 && d.last.generation==9);
    CHECK(push(&m,0));
    ll_retire(&m.active,0);
    CHECK(cl_capture(&m,LL_MODE)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_MODE].ack_unsent==1);
    CHECK(push(&m,0));
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_WORK].clear_unsent==1);
    CHECK(d.expected==10 && d.last.generation==9 && d.last.serial==5);
    /* Same-generation reset lost to mailbox replacement, then an open page
     * lost after handoff. No subtotal credit until the next verified reset. */
    CHECK(cl_capture(&m,LL_MODE)==CL_STORED && cl_capture(&m,LL_OPEN)==CL_REPLACED);
    CHECK(cl_take(&m,d.session,p) && cl_read(&d,p,sizeof p)==CL_CENSORED && d.missing==1);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CENSORED && d.censored==1 && d.missing==2);
    CHECK(d.reason[LL_WORK].segments==1 && d.expected==11);
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_WORK].segments==2);
    CHECK(push(&m,0));
    ll_gap(&m.active);
    CHECK(cl_capture(&m,LL_REBUILD)==CL_STORED && cl_take(&m,d.session,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CENSORED && d.last.fault==CG_GAP);
    CHECK(d.censored==2 && d.reason[LL_REBUILD].segments==1);
    CHECK(!cl_finish(&d,1));
    CHECK(cl_finish(&d,m.active.serial+2) && d.partial && d.missing==4);
    CHECK(cl_read(&d,p,sizeof p)==CL_INVALID);

    /* CRC-valid semantic errors and a regression in cumulative counts. */
    CHECK(cl_init(&m,1) && cl_begin(&d,7,1));
    CHECK(push(&m,0));
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,8,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_INVALID);
    CHECK(cl_init(&m,1) && push(&m,0));
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    for (unsigned k=0;k<12;k++) {
        m.waiting=d.last;
        m.waiting.serial=2;
        switch(k) {
        case 0: m.waiting.enqueued++; break;
        case 1: m.waiting.first_tx=2; break;
        case 2: m.waiting.retries=1; break;
        case 3: m.waiting.reset_reason=LL_MODE; break;
        case 4: m.waiting.pending=0; break;
        case 5: m.waiting.peak=65; break;
        case 6: m.waiting.generation=2; break;
        case 7: m.waiting.origin_other=1; break;
        case 8: m.waiting.clear_sent=1; break;
        case 9: m.waiting=(struct ll){.generation=1,.serial=2}; break;
        case 10: m.waiting.serial=1; m.waiting.polls++; break;
        case 11: m.waiting.closed=1; break;
        }
        CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_INVALID && d.last.serial==1);
    }
    CHECK(cl_finish(&d,1) && d.partial);

    CHECK(cl_init(&m,1) && cl_begin(&d,7,1));
    ll_poll(&m.active,1);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    m.waiting=d.last;
    m.waiting.serial++;
    m.waiting.ready=0;
    CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_INVALID);
    ll_poll(&m.active,0);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    for (unsigned i=0;i<LL_CAPACITY;++i) CHECK(push(&m,i));
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED);
    ++m.waiting.polls;
    ++m.waiting.positive;
    m.waiting.ready=1;
    CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_INVALID);
    CHECK(!d.reason[LL_WORK].segments);
    CHECK(cl_capture(&m,4)==CL_STOP);
    m.active.serial=UINT32_MAX-1;
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STOP && m.waiting.serial==UINT32_MAX);
    CHECK(cl_init(&m,0) && cl_begin(&d,7,0));
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED && cl_capture(&m,LL_WORK)==CL_REPLACED);
    CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_CENSORED);
    CHECK(d.missing==1 && d.expected==2 && !d.reason[LL_WORK].segments);
    CHECK(cl_capture(&m,LL_MODE)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_MODE].segments==1);
    CHECK(cl_finish(&d,3) && !d.partial);

    /* A CRC-valid page may still contradict the previous sent head. */
    CHECK(cl_init(&m,1) && cl_begin(&d,7,1) && push(&m,0) && push(&m,1));
    ll_tx_start(&m.active,0);
    ll_tx_done(&m.active,0);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    m.waiting=d.last;
    m.waiting.serial++;
    m.waiting.pending--;
    m.waiting.ack_unsent++;
    CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_INVALID);
    ll_retire(&m.active,0);
    CHECK(cl_capture(&m,LL_OPEN)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_OPEN);
    m.waiting=d.last;
    m.waiting.serial++;
    m.waiting.retries++;
    CHECK(cl_take(&m,7,p) && cl_read(&d,p,sizeof p)==CL_INVALID);
    ll_tx_start(&m.active,1);
    ll_tx_done(&m.active,1);
    ll_tx_start(&m.active,1);
    ll_tx_done(&m.active,1);
    CHECK(cl_capture(&m,LL_WORK)==CL_STORED && cl_take(&m,7,p));
    CHECK(cl_read(&d,p,sizeof p)==CL_CLOSED && d.reason[LL_WORK].retries==1);
    return 0;
}
int main(void) { return test() || replay(); }
#endif
