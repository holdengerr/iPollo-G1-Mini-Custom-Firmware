/* Redirect only the test translation unit. No real descriptor or device. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
static uint64_t now;
static uint32_t data[14];
static int reads,writes,short_at,fail_at;
static int fake_clock(clockid_t clock,struct timespec *t)
{
    assert(clock==CLOCK_MONOTONIC);
    now+=1000;
    t->tv_sec=now/1000000000;
    t->tv_nsec=now%1000000000;
    return 0;
}
static ssize_t fake_write(int fd,const void *src,size_t n)
{
    static const unsigned char low[]={0xec,0xe8,0xf0,0xf4,0xf8,0xfc,0xec};
    const unsigned char *a=src;
    assert(fd==9 && n==4 && writes==reads && writes<14);
    assert(!a[0] && !a[1] && a[2]==0x4c && a[3]==low[writes==11 ? 5 : writes==12 ? 4 : writes%7]);
    ++writes;
    if (writes==fail_at) { errno=EINTR; return -1; }
    return 4;
}
static ssize_t fake_read(int fd,void *dst,size_t n)
{
    assert(fd==9 && n==4 && writes==reads+1 && reads<14);
    uint32_t x=data[reads++];
    for (unsigned i=0;i<4;i++) ((uint8_t *)dst)[i]=(uint8_t)(x>>(24-8*i));
    return reads==short_at?3:4;
}
#define clock_gettime fake_clock
#define write fake_write
#define read fake_read
#include "sense_host.c"

static void generation(uint32_t seq,uint32_t temp,uint32_t phase,uint32_t count)
{
    reads=writes=fail_at=short_at=0;
    for (int i=0;i<14;i+=7) {
        data[i]=data[i+6]=seq;
        data[i+1]=88;
        data[i+2]=~seq;
        data[i+3]=temp|(~temp<<16);
        data[i+(i?5:4)]=phase;
        data[i+(i?4:5)]=count;
    }
}
static enum g1_sense_result take(struct g1_sense *s)
{
    return g1_sense_take(s,9,77,88,now+10000000);
}
int main(void)
{
    now=1000000000;
    struct g1_sense s={0};
    generation(0,0,0,0);
    assert(take(&s)==G1_SENSE_PRIME && s.reason==G1_SENSE_UNPRIMED);
    generation(2,0x1112,1,0);
    assert(take(&s)==G1_SENSE_PRIME && !s.floor_ns && s.reason==G1_SENSE_INITIAL);
    uint64_t first=s.trace.begin_ns;
    generation(3,0,1,1);
    assert(take(&s)==G1_SENSE_PRIME && s.reason==G1_SENSE_BUSY && !s.floor_ns);
    generation(4,0x1122,2,1);
    data[0]=3;
    assert(take(&s)==G1_SENSE_PRIME && s.reason==G1_SENSE_BUSY && !s.floor_ns);
    generation(8,0x1950,3,2);
    assert(take(&s)==G1_SENSE_READY && s.floor_ns==first && s.seq==8 &&
           s.commands==2 && s.phase==3 && s.trace.used==14 && reads==14);
    uint64_t second=s.trace.begin_ns;
    now+=400000000;
    generation(8,0x1950,3,2);
    data[11]=3;
    assert(take(&s)==G1_SENSE_PRIME && s.reason==G1_SENSE_BUSY && s.floor_ns==first);
    generation(8,0x1950,3,3);
    assert(take(&s)==G1_SENSE_READY && s.floor_ns==first && s.commands==3);
    struct g1_sense stale=s;
    generation(10,0x1200,3,0x80000003u);
    /* Both COMMANDS accesses return the previous physical word. */
    data[5]=data[4];
    data[11]=data[10];
    assert(take(&stale)==G1_SENSE_FAULT && stale.reason==G1_SENSE_COMMAND &&
           stale.floor_ns==first && stale.failed);
    uint64_t duplicate=s.trace.begin_ns;
    assert(duplicate>second && s.stable_ns==duplicate && s.floor_ns==first);
    now+=100000000;
    generation(10,0x1200,4,3);
    assert(take(&s)==G1_SENSE_READY && s.floor_ns==duplicate && s.phase==4);
    struct g1_sense prior=s;
    for (int k=0;k<9;k++) {
        s=prior;
        generation(12,0x1210,4,4);
        if (k==0) data[9]^=1;
        if (k==1) data[10]^=65536;
        if (k==2) generation(12,0x1951,4,4);
        if (k==3) generation(12,0x10aa,4,4);
        if (k==4) data[0]=2;
        if (k==5) data[8]=99;
        if (k==6) data[11]=0x80000000u;
        if (k==7) data[11]=2;
        if (k==8) generation(10,0x1220,4,4);
        assert(take(&s)==G1_SENSE_FAULT && s.failed);
    }
    s=prior;
    generation(12,0x1100,4,3);
    fail_at=2;
    assert(take(&s)==G1_SENSE_FAULT && writes==2 && reads==1 &&
           s.trace.transfer[1].pointer_errno==EINTR && s.trace.transfer[1].read_rc==-2);
    assert(take(&s)==G1_SENSE_FAULT && writes==2);
    s=prior;
    generation(12,0x1100,4,3);
    short_at=1;
    assert(take(&s)==G1_SENSE_FAULT && reads==1 && s.trace.transfer[0].read_rc==3);
    s=prior;
    generation(12,0x1100,4,3);
    assert(g1_sense_take(&s,9,77,88,now+4000)==G1_SENSE_FAULT &&
           writes==1 && reads==0 && s.reason==G1_SENSE_TIME);
    s=prior;
    generation(12,0x1100,4,3);
    assert(g1_sense_take(&s,9,78,88,now+10000000)==G1_SENSE_FAULT && !writes);
    s=prior;
    now+=1000000000;
    assert(take(&s)==G1_SENSE_FAULT && !writes);
    puts("PASS redirected sensor framing, two-generation floor, busy, corruption, time and I/O refusal");
}
