#include "observer.h"
#include <stddef.h>

#ifdef RV_MODEL
#define CHECK(expr) do { if (!(expr)) return 1; } while (0)
#else
#include <stdio.h>
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "%s:%d failed %s\n", __FILE__, __LINE__, #expr); \
    return 1; } } while (0)
#endif

_Static_assert(LL_CAPACITY==64 && sizeof(struct ll)==40,"queue extent");
_Static_assert(offsetof(struct ll,positive)==12 && offsetof(struct ll,peak)==30 &&
               offsetof(struct ll,clear_unsent)==39,"counter layout");

static int push(struct ll *s, unsigned i, uint32_t origin)
{
    ll_poll(s,1);
    ll_extract(s,origin);
    return ll_enqueue(s,i);
}

static void send(struct ll *s,unsigned i)
{
    ll_tx_start(s,i);
    ll_tx_done(s,i);
}

static int capacity(void)
{
    struct ll s,r;
    ll_init(&s,0);
    for (unsigned i=0;i<64;++i) CHECK(push(&s,i,0));
    ll_check(&s,64,0,0);
    ll_poll(&s,0);
    send(&s,0);
    ll_snapshot(&s,&r);
    CHECK(!r.fault && r.pending==64 && r.peak==64 && r.first_tx==1);
    /* No retirement at equal cursors in the stock replay. */
    ll_poll(&s,1);
    CHECK(s.fault==CG_FULL && s.positive==65 && s.extracted==64);
    ll_extract(&s,0);
    CHECK(!ll_enqueue(&s,0));
    ll_close(&s,LL_WORK,&r);
    CHECK(r.closed && r.fault==CG_FULL && r.pending==64 && !r.clear_sent && !r.clear_unsent);
    CHECK(!s.fault && s.generation==1 && !s.pending && s.serial==2);
    CHECK(push(&s,0,1));
    ll_gap(&s); /* A relay copy has no local READY. Mark it before touching the slot. */
    CHECK(!ll_enqueue(&s,1));
    ll_retire(&s,0);
    ll_close(&s,LL_MODE,&r);
    CHECK(r.fault==CG_GAP && !r.ack_unsent && r.enqueued==1 && !r.clear_unsent);
    CHECK(!s.fault && s.generation==1);
    CHECK(!ll_enqueue(&s,0) && s.fault==CG_ORDER);
    return 0;
}

static int wrong_index(void)
{
    struct ll s,r;
    for (unsigned i=0;i<9;++i) {
        ll_init(&s,10);
        CHECK(push(&s,0,10));
        switch(i) {
        case 0: ll_check(&s,0,1,0); break;
        case 1: ll_check(&s,1,0,0); break;
        case 2: ll_check(&s,1,1,1); break;
        case 3: CHECK(!push(&s,0,10)); break;
        case 4: CHECK(!push(&s,65,10)); break;
        case 5: ll_tx_start(&s,1); break;
        case 6: ll_tx_start(&s,0); ll_tx_done(&s,1); break;
        case 7: ll_retire(&s,64); break;
        case 8: ll_retire(&s,1); break;
        }
        ll_close(&s,LL_REBUILD,&r);
        CHECK(r.fault==(i<5?CG_INDEX:CG_ORDER) && r.pending==1 && !r.first_tx);
        CHECK(!r.ack_sent && !r.ack_unsent && !r.clear_unsent && !r.clear_sent);
    }
    return 0;
}

static int ordering(void)
{
    struct ll s,r;
    for (unsigned i=0;i<10;++i) {
        ll_init(&s,0);
        CHECK(push(&s,0,0));
        if (i<4) ll_tx_start(&s,0);
        if (i>=4 && i<8) { ll_poll(&s,1); ll_extract(&s,0); }
        switch(i) {
        case 0: ll_poll(&s,1); break;
        case 1: ll_tx_start(&s,0); break;
        case 2: ll_retire(&s,0); break;
        case 3: ll_snapshot(&s,&r); break;
        case 4: ll_poll(&s,0); break;
        case 5: ll_retire(&s,0); break;
        case 6: ll_tx_start(&s,0); break;
        case 7: break; /* close with a staged extraction */
        case 8: ll_tx_done(&s,0); break;
        case 9: ll_extract(&s,0); break;
        }
        ll_close(&s,LL_WORK,&r);
        CHECK(r.fault==((i==3 || i==7)?CG_GAP:CG_ORDER));
        CHECK(r.closed && r.pending==1 && !r.clear_sent && !r.clear_unsent && !r.first_tx);
    }
    ll_init(&s,0);
    CHECK(push(&s,0,0));
    ll_tx_start(&s,0);
    ll_close(&s,LL_REBUILD,&r);
    CHECK(r.fault==CG_GAP && r.tx && r.closed);
    CHECK(push(&s,0,0));
    ll_tx_done(&s,0); /* late callback, no active transmission */
    CHECK(s.fault==CG_ORDER && !s.first_tx);
    return 0;
}

static int resets(void)
{
    struct ll s,r;
    ll_init(&s,7);
    ll_poll(&s,0);
    ll_poll(&s,1);
    CHECK(push(&s,0,6));
    CHECK(push(&s,1,LL_UNKNOWN));
    ll_snapshot(&s,&r);
    CHECK(r.serial==1 && !r.closed && r.polls==4 && r.positive==3);
    CHECK(r.extracted==2 && r.origin_other==1 && r.origin_unknown==1);
    ll_snapshot(&s,&r); /* discard one row, retain serial evidence */
    send(&s,0);
    send(&s,0);
    ll_close(&s,LL_REBUILD,&r);
    CHECK(!r.fault && r.generation==7 && r.serial==3 && r.closed && r.reset_reason==LL_REBUILD);
    CHECK(r.clear_sent==1 && r.clear_unsent==1 && r.retries==1 && !r.pending);
    CHECK(push(&s,0,7));
    ll_retire(&s,0);
    ll_close(&s,LL_MODE,&r);
    CHECK(!r.fault && r.ack_unsent==1 && r.generation==7 && r.reset_reason==LL_MODE);
    CHECK(s.generation==7 && s.serial==4 && !s.pending && !s.peak);
    ll_close(&s,LL_WORK,&r);
    CHECK(!r.fault && r.generation==7 && r.serial==5 && r.reset_reason==LL_WORK);
    CHECK(s.generation==8 && !s.fault && !s.polls && !s.origin_other);
    ll_close(&s,LL_OPEN,&r);
    CHECK(s.fault==CG_ORDER && s.serial==5 && s.generation==8);
    ll_init(&s,8);
    ll_close(&s,LL_WORK,&s);
    CHECK(s.fault==CG_ORDER && s.generation==8);
    return 0;
}

static int limits(void)
{
    struct ll s,r;
    ll_init(&s,0);
    s.polls=UINT32_MAX;
    ll_poll(&s,0);
    CHECK(s.fault==CG_EXHAUSTED && s.polls==UINT32_MAX);
    ll_init(&s,0);
    CHECK(push(&s,0,0));
    send(&s,0);
    for (unsigned k=0;k<UINT16_MAX;++k) send(&s,0);
    CHECK(!s.fault && s.retries==UINT16_MAX && s.first_tx==1);
    send(&s,0);
    CHECK(s.fault==CG_EXHAUSTED && s.retries==UINT16_MAX);
    ll_init(&s,0);
    for (unsigned k=0;k<UINT16_MAX;++k) {
        unsigned i=k&63u;
        CHECK(push(&s,i,LL_UNKNOWN));
        send(&s,i);
        ll_retire(&s,i);
        ll_check(&s,0,(i+1)&63u,(i+1)&63u);
    }
    CHECK(!s.fault && s.origin_unknown==UINT16_MAX && s.first_tx==UINT16_MAX);
    CHECK(s.positive==UINT16_MAX && s.ack_sent==UINT16_MAX && s.enqueued==UINT16_MAX);
    ll_poll(&s,1);
    CHECK(s.fault==CG_EXHAUSTED && s.positive==UINT16_MAX && s.polls==UINT16_MAX);
    ll_init(&s,LL_UNKNOWN-1);
    ll_close(&s,LL_WORK,&r);
    CHECK(!r.fault && s.generation==LL_UNKNOWN && s.fault==CG_EXHAUSTED);
    ll_init(&s,0);
    s.serial=UINT32_MAX-1;
    ll_close(&s,LL_WORK,&r);
    CHECK(!r.fault && r.serial==UINT32_MAX && s.fault==CG_EXHAUSTED);
    ll_snapshot(&s,&r);
    CHECK(r.fault==CG_EXHAUSTED && r.serial==UINT32_MAX);
    return 0;
}

/* Independent per-slot sent flags across cursor wraps and mixed retirements. */
static int mixed(void)
{
    struct ll s,r;
    unsigned char sent[64];
    unsigned i=0,j=0,n=0,first=0,retry=0,yes=0,no=0,queued=0,peak=0;
    uint32_t x=123456789;
    ll_init(&s,1);
    for (unsigned k=0;k<8192;++k) {
        x^=x<<13; x^=x>>17; x^=x<<5;
        if (!n || (n<63 && !(x&1))) {
            CHECK(push(&s,i,1));
            sent[i]=0;
            i=(i+1)&63u;
            ++queued;
            if (++n>peak) peak=n;
        } else if (x&2) {
            send(&s,j);
            if (sent[j]) ++retry;
            else ++first;
            sent[j]=1;
        } else {
            ll_retire(&s,j);
            if (sent[j]) ++yes;
            else ++no;
            j=(j+1)&63u;
            --n;
        }
        ll_check(&s,n,i,j);
        CHECK(!s.fault && s.first_tx==first && s.retries==retry);
        CHECK(s.ack_sent==yes && s.ack_unsent==no && s.enqueued==queued && s.peak==peak);
    }
    unsigned unsent=0;
    for (unsigned k=0;k<n;++k) unsent+=!sent[(j+k)&63u];
    ll_close(&s,LL_WORK,&r);
    CHECK(!r.fault && r.clear_unsent==unsent && r.clear_sent==n-unsent);
    CHECK(queued==yes+no+r.clear_sent+r.clear_unsent && first==yes+r.clear_sent);
    CHECK(queued>64 && yes && no && retry);
    return 0;
}

static int run(void)
{
    return capacity() || wrong_index() || ordering() || resets() || limits() || mixed();
}

#ifdef RV_MODEL
void _start(void)
{
    register int result __asm__("a0")=run();
    register int exit_nr __asm__("a7")=93;
    __asm__ volatile("ecall" : : "r"(result),"r"(exit_nr) : "memory");
    __builtin_unreachable();
}
#else
int main(void) { return run(); }
#endif
