/* Isolated association tests. All timestamps, frames and sensor codes are synthetic. */
#include "query.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void finish(uint8_t *p,size_t n)
{
    uint16_t crc=gl_crc(p+2,n-4);
    p[n-2]=(uint8_t)(crc>>8);
    p[n-1]=(uint8_t)crc;
}

static void report(uint8_t *p,uint32_t seq,uint32_t id,uint32_t turn)
{
    size_t n=id?28:24;
    tq_pack(p,id?UINT32_C(0xd5770301):UINT32_C(0xd5770101));
    tq_pack(p+4,7);
    tq_pack(p+8,seq);
    tq_pack(p+12,turn);
    tq_pack(p+16,turn+1);
    p[20]=0x16;
    p[21]=0x03;
    if (id) tq_pack(p+22,id);
    finish(p,n);
}

int main(void)
{
    uint8_t request[GL_META], packet[TQ_TEMP_SIZE];
    struct tq_device device={0};
    uint32_t tag=0;
    assert(!tq_capture(&device,&tag) && !tag);
    struct tq_host h={.session=7};
    assert(!tq_observed(&h,10) && !h.failed);
    report(packet,1,0,0);
    assert(tq_sample(&h,20,packet,24));
    assert(tq_issue(&h,100,request));
    assert(!gl_size(request[2])); /* separate framing from the job/ACK stream */
    for (unsigned k=0;k<GL_META;k++) {
        struct tq_host short_write=h;
        assert(!tq_written(&short_write,101,k) && short_write.failed);
        assert(!tq_request(&device,7,request,k));
    }
    for (unsigned k=0;k<GL_META*8;k++) {
        uint8_t mask=(uint8_t)(1u<<(k%8));
        request[k/8]^=mask;
        assert(!tq_request(&device,7,request,sizeof request) && !device.request);
        request[k/8]^=mask;
    }
    struct tq_host premature=h;
    report(packet,2,1,64);
    assert(!tq_sample(&premature,101,packet,sizeof packet) && premature.failed);
    assert(tq_written(&h,102,sizeof request));
    struct tq_host unanswered=h;
    assert(tq_tick(&unanswered,1099) && !tq_observed(&unanswered,1099));
    assert(!tq_tick(&unanswered,1100) && unanswered.failed);
    assert(!tq_request(&device,8,request,sizeof request));
    assert(tq_request(&device,7,request,sizeof request));
    assert(!tq_request(&device,7,request,sizeof request));
    struct tq_host overlap=h;
    assert(!tq_issue(&overlap,103,request));
    /* An older report can still be in flight. It cannot answer this request. */
    report(packet,2,0,64);
    assert(tq_sample(&h,110,packet,24) && !tq_observed(&h,110));
    assert(!tq_complete(&device,1));
    assert(tq_capture(&device,&tag) && tag==1);
    assert(!tq_capture(&device,&tag) && !tq_complete(&device,2));
    report(packet,3,tag,128);
    for (unsigned k=0;k<sizeof packet;k++) {
        struct tq_host prefix=h;
        assert(!tq_sample(&prefix,120,packet,k) && prefix.failed);
    }
    for (unsigned k=0;k<sizeof packet*8;k++) {
        struct tq_host corrupt=h;
        uint8_t mask=(uint8_t)(1u<<(k%8));
        packet[k/8]^=mask;
        assert(!tq_sample(&corrupt,120,packet,sizeof packet) && corrupt.failed);
        packet[k/8]^=mask;
    }
    for (unsigned k=0;k<8;k++) {
        struct tq_host bad=h;
        uint8_t copy[sizeof packet];
        memcpy(copy,packet,sizeof copy);
        switch (k) {
        case 0: tq_pack(copy+4,8); break;
        case 1: tq_pack(copy+8,4); break;
        case 2: tq_pack(copy+12,65); break;
        case 3: tq_pack(copy+16,130); break;
        case 4: copy[20]=0x1a; break;
        case 5: tq_pack(copy+22,2); break;
        case 6: copy[20]=0x19; copy[21]=0x51; break;
        default: tq_pack(copy+16,1153); break;
        }
        finish(copy,sizeof copy);
        assert(!tq_sample(&bad,120,copy,sizeof copy) && bad.failed);
    }
    assert(tq_sample(&h,120,packet,sizeof packet));
    assert(h.tagged_sequence==3 && h.tagged_turn==128 && h.tagged_bcd==0x1603);
    assert(h.lower==100 && h.received_at==120 && h.received==1);
    assert(tq_complete(&device,tag) && !tq_complete(&device,tag));
    assert(!tq_capture(&device,&tag));
    struct tq_host exhausted=h;
    exhausted.sequence=UINT32_MAX;
    assert(!tq_issue(&exhausted,130,request) && exhausted.failed);
    struct tq_host replay=h;
    assert(!tq_sample(&replay,130,packet,sizeof packet));
    report(packet,4,0,192);
    assert(tq_sample(&h,501,packet,24) && h.tagged_sequence==3 && h.lower==100);
    assert(tq_issue(&h,900,request) && tq_written(&h,901,sizeof request));
    assert(tq_request(&device,7,request,sizeof request));
    assert(tq_capture(&device,&tag) && tag==2);
    report(packet,5,tag,256);
    assert(!tq_complete(&device,1) && tq_complete(&device,tag));
    struct tq_host timely=h;
    assert(tq_sample(&timely,1099,packet,sizeof packet) && timely.lower==900);
    assert(tq_observed(&h,1099));
    assert(!tq_sample(&h,1100,packet,sizeof packet) && h.failed);
    assert(!tq_observed(&h,1101));
    assert(!tq_observed(&timely,1098) && timely.failed);
    puts("PASS optional temperature association, time bounds and packet faults");
    return 0;
}
