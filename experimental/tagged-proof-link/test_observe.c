/* Self-contained synthetic observer frames. Never contacts a transport. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "link.h"
#include "observe.h"

static uint8_t packet[OBS_BYTES];
static struct obs_report report;
static const struct obs_reader initial={.session=11};

static void word(unsigned off,uint32_t v)
{
    for (unsigned i=0;i<4;i++) packet[off+i]=(uint8_t)(v>>(24-8*i));
}

static void seal(void)
{
    uint16_t crc=gl_crc(packet+2,sizeof packet-4);
    packet[54]=crc>>8;
    packet[55]=crc;
}

static void prefix(uint32_t serial,uint8_t type)
{
    memset(packet,0,sizeof packet);
    packet[0]=0xd5;
    packet[1]=0x76;
    packet[2]=1;
    packet[3]=type;
    word(4,initial.session);
    word(8,serial);
}

/* Build endpoints by iterating events, independently of the decoder. */
static void span(uint32_t serial,uint32_t seq,uint32_t turn,unsigned count,unsigned first)
{
    prefix(serial,OBS_RUN|count);
    for (unsigned i=0;i<count;i++) {
        unsigned base=i?32:12;
        if (!i || i+1==count) {
            word(base,seq);
            word(base+4,turn);
            word(base+8,7);
            packet[base+16]=first;
            packet[base+17]=GL_QUEUE;
            packet[base+18]=3;
        }
        seq++;
        if (first==GL_BLOCKED) { turn++; first=GL_OBSERVED; }
        else first=GL_BLOCKED;
    }
}

static int readback(struct obs_reader *r)
{
    seal();
    return obs_read(r,packet,sizeof packet,&report);
}

static void valid(void)
{
    unsigned checked=0;
    for (unsigned start=0;start<=1;start++)
        for (unsigned count=3;count<=OBS_RUN_MAX-start;count++) {
            struct obs_reader r=initial;
            r.event=50;
            uint32_t turn=0x3fffffff-(count-1+start)/2;
            unsigned event=start?GL_BLOCKED:GL_OBSERVED;
            span(1,51,turn,count,event);
            assert(readback(&r)==1 && report.n==count && r.event==50+count);
            assert(!r.censored && !report.censor);
            for (unsigned i=0;i<count;i++) {
                const struct obs_event *v=report.events+i;
                assert(v->event==event && v->sequence==51+i && v->turn==turn);
                assert(v->depth==GL_QUEUE && v->job==7 && v->rescues==3);
                assert(!v->id && !v->verdict);
                if (event==GL_BLOCKED) { turn++; event=GL_OBSERVED; }
                else event=GL_BLOCKED;
            }
            checked++;
        }
    printf("%u endpoint expansions\n",checked);
}

static void malformed(void)
{
    for (unsigned k=0;k<24;k++) {
        struct obs_reader r=initial;
        span(1,1,20,6,GL_OBSERVED);
        switch (k) {
        case 0: packet[3]=OBS_RUN; break;
        case 1: packet[3]=OBS_RUN+1; break;
        case 2: packet[3]=OBS_RUN+2; break;
        case 3: packet[3]=OBS_RUN+65; break;
        case 4: packet[3]=255; break;
        case 5: word(12,0); break;
        case 6: word(32,7); break;
        case 7: word(36,21); break;
        case 8: word(40,8); break;
        case 9: word(24,1); break;
        case 10: word(44,2); break;
        case 11: packet[28]=GL_EXTRACT; break;
        case 12: packet[48]=GL_OBSERVED; break;
        case 13: packet[29]=GL_QUEUE-1; break;
        case 14: packet[49]=GL_QUEUE+1; break;
        case 15: packet[50]=2; break;
        case 16: packet[30]=4; break;
        case 17: packet[31]=GL_ADMITTED; break;
        case 18: packet[51]=GL_DUP; break;
        case 19: packet[52]=2; break;
        case 20: packet[53]=2; break;
        case 21: span(1,UINT32_MAX-2,20,6,GL_OBSERVED); break;
        case 22: span(1,1,0x3ffffffeu,6,GL_OBSERVED); break;
        case 23: word(20,0);word(40,0);break;
        }
        assert(readback(&r)==-1 && r.censored && !r.event && !report.n);
    }
    span(1,1,12,64,GL_OBSERVED);
    seal();
    for (unsigned j=0;j<OBS_BYTES;j++) {
        struct obs_reader r=initial;
        assert(obs_read(&r,packet,j,&report)==-1 && r.censored);
        for (unsigned bit=1;bit<256;bit*=2) {
            packet[j]^=bit;
            r=initial;
            assert(obs_read(&r,packet,OBS_BYTES,&report)==-1 && r.censored);
            packet[j]^=bit;
        }
    }
    puts("24 malformed run checks, 56 short packets and 448 bit changes rejected");
}

static void sequencing(void)
{
    struct obs_reader r=initial;
    span(1,1,1,4,GL_OBSERVED);
    word(4,12);
    assert(!readback(&r) && !r.packet && !r.event);
    word(4,11);
    assert(readback(&r)==1 && report.n==4);
    assert(!readback(&r) && !report.n && r.packet==1 && r.event==4);
    span(3,10,6,6,GL_OBSERVED);
    assert(readback(&r)==1 && r.lost_packets==1 && r.lost_events==5 && report.censor);
    assert(report.first_missing==5 && report.last_missing==9 && r.event==15);
    span(4,16,9,4,GL_OBSERVED);
    assert(readback(&r)==1 && !report.censor && r.censored);
    span(5,18,12,6,GL_OBSERVED);
    assert(readback(&r)==-1 && !report.n && r.event==19);
    r=initial;
    r.event=UINT32_MAX-64;
    span(1,UINT32_MAX-63,1,64,GL_OBSERVED);
    packet[53]=1;
    assert(readback(&r)==1 && r.event==UINT32_MAX && r.censored && report.censor);
    span(2,1,33,4,GL_OBSERVED);
    assert(readback(&r)==-1 && r.event==UINT32_MAX);
    r=initial;
    prefix(1,16);
    word(12,16384);
    word(16,1);
    assert(readback(&r)==1 && r.pending==1);
    span(2,1,100,4,GL_OBSERVED);
    assert(readback(&r)==1 && !r.pending && r.broken_snapshots==1 && report.censor);
    prefix(3,18);
    word(12,16384);
    word(16,4);
    assert(readback(&r)==1 && !report.snapshot_ok && report.censor);
    puts("sessions, packet replay, gaps, overlap, flagged saturation and interrupted freeze passed");
}

static void probes(void)
{
    for (unsigned i=0;i<4;i++) {
        struct obs_reader r=initial;
        r.event=50;
        if (i==0) span(1,51,100,64,GL_BLOCKED);
        if (i==1) {
            r.event=UINT32_MAX-4;
            span(1,UINT32_MAX-3,100,4,GL_OBSERVED);
        }
        if (i>=2) {
            span(1,51,100,4,GL_OBSERVED);
            assert(readback(&r)==1);
            span(2,55,i==2?99:102,4,i==2?GL_OBSERVED:GL_BLOCKED);
        }
        uint32_t before=r.event;
        assert(readback(&r)==-1 && r.censored && !report.n && r.event==before);
    }
}

static void boundaries(void)
{
    struct obs_reader r=initial;
    span(1,1,1,3,GL_OBSERVED);
    assert(readback(&r)==1);
    span(2,4,2,3,GL_BLOCKED);
    assert(readback(&r)==1 && !r.censored);
    span(3,8,5,3,GL_BLOCKED);
    assert(readback(&r)==1 && r.censored && report.first_missing==7 && report.last_missing==7);
    for (unsigned i=0;i<5;++i) {
        r=initial;
        span(1,1,1,3,GL_OBSERVED);
        assert(readback(&r)==1);
        span(2,4,2,3,GL_BLOCKED);
        packet[3]=1;
        if (i==1) word(16,3);
        if (i==2) word(20,8);
        if (i==3) packet[30]=1;
        if (i==4) word(16,0x40000000u);
        assert(readback(&r)==(i ? -1 : 1));
    }
    r=initial;
    prefix(1,16);
    word(12,16384);
    word(16,UINT32_MAX);
    assert(readback(&r)==-1 && r.censored);
    puts("cross-frame checks, censored gaps and limit checks passed");
}

int main(void)
{
    valid();
    malformed();
    sequencing();
    probes();
    boundaries();
    return 0;
}
