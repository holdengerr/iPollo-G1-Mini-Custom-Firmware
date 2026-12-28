#include "wire.h"
#include <string.h>

/* Same byte order and frame shapes as combined-host/combined.lua and
 * perf-native-rx/g1rx.c. The caller owns all I/O, deadlines and custody. */
const uint8_t tw_ack[TW_SHORT]={255,85,5,0,165,165,187,129};
const uint8_t tw_nack[TW_SHORT]={255,85,5,0,245,245,239,203};
const uint8_t tw_algo[TW_SHORT]={255,85,2,0,164,164,201,188};

static uint16_t crc(const uint8_t *p,unsigned n)
{
    uint16_t v=0;
    for(unsigned i=2;i<n-2;i++) {
        v^=(uint16_t)p[i]<<8;
        for(unsigned j=0;j<8;j++)
            v=(uint16_t)((v<<1)^((v&0x8000u)?0x1021u:0u));
    }
    return v;
}

static bool valid(const uint8_t *p,unsigned n)
{
    return crc(p,n)==((unsigned)p[n-2]<<8|p[n-1]);
}

bool tw_work(uint8_t out[TW_WORK],const uint8_t header[238],const uint8_t seed[8],unsigned lane)
{
    if(!out || !header || !seed || lane<1 || lane>3) return false;
    uint8_t job[TW_WORK]={255,85,0,0};
    memcpy(job+4,header,238);
    memcpy(job+242,seed,8);
    job[244]=(job[244]&0xcfu)|(lane<<4);
    job[245]=0;
    job[257]=1;
    uint16_t c=crc(job,TW_WORK);
    job[258]=(uint8_t)(c>>8);
    job[259]=(uint8_t)c;
    memcpy(out,job,sizeof job);
    return true;
}

static void consume(struct tw_rx *r,unsigned n)
{
    r->used-=n;
    r->partial_since=0;
    memmove(r->buf,r->buf+n,r->used);
    memmove(r->capture,r->capture+n,r->used*sizeof r->capture[0]);
}

static bool status(const uint8_t *p)
{
    return p[0]==255 && p[1]==85 && p[2]==3 && valid(p,TW_SHORT);
}

static bool recover(struct tw_rx *r,uint64_t now)
{
    /* Only discard a stalled partial proof when two consecutive
     * CRC-valid status frames establish the new boundary. */
    if(now-r->partial_since<1500000000ULL) return false;
    for(unsigned i=4;i+2*TW_SHORT<=r->used;i++) {
        if(status(r->buf+i) && status(r->buf+i+TW_SHORT)) {
            consume(r,i);
            r->discarded+=i;
            r->partial++;
            return true;
        }
    }
    return false;
}

static void sensor(struct tw_frame *f)
{
    uint16_t raw=((uint16_t)f->bytes[4]<<8)|f->bytes[5];
    unsigned code=0;
    for(int shift=12;shift>=0;shift-=4) {
        unsigned digit=(raw>>shift)&15;
        if(digit>9) return;
        code=10*code+digit;
    }
    f->code=(uint16_t)code;
    f->sensor_valid=code!=0;
}

int tw_drain(struct tw_rx *r,uint64_t now,struct tw_frame *f)
{
    if(!r || !f || !now || now<r->last_ns || r->used>TW_PROOF) return -1;
    r->last_ns=now;
    while(r->used) {
        const uint8_t *p=r->buf;
        if(p[0]!=255 || (r->used>=2 && p[1]!=85) ||
           (r->used>=3 && (p[2]<1 || p[2]>5))) {
            consume(r,1);
            r->discarded++;
            continue;
        }
        if(r->used<3) break;
        bool proof=p[2]==4;
        unsigned n=proof?TW_PROOF:TW_SHORT;
        if(r->used<n) {
            if(!proof) break;
            if(!r->partial_since) r->partial_since=r->capture[2];
            if(recover(r,now)) continue;
            break;
        }
        if(!valid(p,n)) {
            r->crc_bad++;
            r->discarded++;
            *f=(struct tw_frame){.type=p[2],.read_ns=r->capture[n-1]};
            consume(r,1);
            if(proof) return 2;
            continue;
        }
        *f=(struct tw_frame){.type=p[2],.len=n,.read_ns=r->capture[n-1]};
        memcpy(f->bytes,p,n);
        if(f->type==3) sensor(f);
        r->valid++;
        consume(r,n);
        return 1;
    }
    return 0;
}

int tw_feed(struct tw_rx *r,uint8_t byte,uint64_t now,struct tw_frame *f)
{
    if(!r || !f || !now || now<r->last_ns || r->used>=TW_PROOF) return -1;
    r->capture[r->used]=now;
    r->buf[r->used++]=byte;
    return tw_drain(r,now,f);
}
