#include "receiver.h"
#include <string.h>

static bool stop(struct receiver *r)
{
    if (r) r->failed = true;
    return false;
}

bool rx_init(struct receiver *r, uint32_t session, uint64_t now, uint64_t gap,
             bool (*deliver)(void *, enum rx_kind, const uint8_t *, size_t), void *ctx)
{
    if (!r || !deliver || !session || !gap) return stop(r);
    memset(r,0,sizeof *r);
    r->session=session;
    r->now=r->last_status=now;
    r->gap=gap;
    r->deliver=deliver;
    r->context=ctx;
    return true;
}

bool rx_tick(struct receiver *r, uint64_t now)
{
    if (!r || !r->session || r->failed || now<r->now ||
        now-r->last_status>=r->gap || (r->used && now-r->began>=r->gap) ||
        (r->pending && now-r->deadline>=r->gap)) return stop(r);
    r->now=now;
    return true;
}

bool rx_issue(struct receiver *r, const uint8_t job[GL_JOB_SIZE], uint64_t now)
{
    struct gl_frame f;
    if (!rx_tick(r,now) || !r->a4 || !gl_read(job,GL_JOB_SIZE,&f) ||
        f.session!=r->session || !gl_inner(f.data,GL_WORK) ||
        f.job!=r->issued+1) return stop(r);
    struct rx_launch *l=&r->launches[f.job%AD_JOBS];
    if (l->job && !l->confirmed) return stop(r);
    *l=(struct rx_launch){.job=f.job,.cutoff=f.id};
    r->issued=f.job;
    return true;
}

static bool sideband(struct receiver *r, enum rx_kind *kind)
{
    const uint8_t *b=r->bytes;
    if (b[2]!=3 || b[3] || gl_crc(b+2,4)!=((unsigned)b[6]<<8 | b[7])) return false;
    if (!r->a4) {
        if (b[4]!=0xa4 || b[5]!=0xa4) return false;
        r->a4=true;
        *kind=RX_A4;
        return true;
    }
    if (r->pending || r->last_started>=r->issued) return false;
    uint16_t sensor=(uint16_t)b[4]<<8|b[5];
    for (int shift=0;shift<16;shift+=4)
        if (((sensor>>shift)&15)>9) return false;
    r->pending=r->last_started+1;
    r->deadline=r->last_status=r->now;
    r->launches[r->pending%AD_JOBS].sensor_bcd=sensor;
    *kind=RX_STATUS;
    return true;
}

static uint32_t th_word(const uint8_t *p)
{
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}

static bool temperature(struct receiver *r,enum rx_kind *kind)
{
    const uint8_t *p=r->bytes;
    if (!r->a4 || r->pending ||
        !((r->size==24 && th_word(p)==0xd5770101u) ||
          (r->size==28 && th_word(p)==0xd5770301u && th_word(p+22))) ||
        th_word(p+4)!=r->session ||
        gl_crc(p+2,r->size-4)!=((unsigned)p[r->size-2]<<8|p[r->size-1])) return false;
    uint32_t seq=th_word(p+8), sampled=th_word(p+12), sent=th_word(p+16);
    uint16_t raw=(uint16_t)p[20]<<8|p[21];
    if (!raw || raw>=0x1951u || seq<=r->thermal_seq || sampled>sent ||
        sent>=0x40000000u || sent-sampled>=1024 ||
        (r->thermal_seq && sampled<=r->thermal_sent)) return false;
    for (unsigned i=0;i<16;i+=4) if (((raw>>i)&15)>9) return false;
    if ((seq==1 && sampled!=0) || (sent&63u)!=1u) return false;
    r->thermal_gaps+=seq-r->thermal_seq-1;
    r->thermal_seq=seq;
    r->thermal_turn=sampled;
    r->thermal_sent=sent;
    r->thermal_bcd=raw;
    r->thermal_arrival=r->now;
    *kind=RX_THERMAL;
    return true;
}

static bool complete(struct receiver *r, enum rx_kind *kind)
{
    uint8_t *b=r->bytes;
    if (b[0]==0xff) return sideband(r,kind);
    if (!r->a4) return false;
    if (b[0]==0xd5 && b[1]==0x77) return temperature(r,kind);
    if (b[0]==0xd5) {
        if (r->pending) return false;
        *kind=RX_TRACE;
        return true; /* Dedicated reader must verify page and sequence. */
    }
    struct gl_frame f;
    if (!gl_read(b,r->size,&f) || f.session!=r->session) return false;
    struct rx_launch *l=&r->launches[f.job%AD_JOBS];
    if (l->job!=f.job) return false;
    if (f.kind==GL_STARTED) {
        if (l->cutoff!=f.id) return false;
        if (l->confirmed) {
            *kind=RX_REPEAT;
            return !r->pending && f.job==r->last_started;
        }
        if (f.job!=r->pending) return false;
        l->confirmed=true;
        r->last_started=f.job;
        r->pending=0;
        *kind=RX_START;
        return true;
    }
    *kind=RX_RESULT;
    return f.kind==GL_PROOF && !r->pending && l->confirmed &&
           gl_inner(f.data,GL_RESULT) && !f.data[182] && !f.data[183] &&
           l->sensor_bcd==((unsigned)f.data[180]<<8 | f.data[181]);
}

bool rx_byte(struct receiver *r, uint8_t byte, uint64_t now)
{
    if (!rx_tick(r,now) || r->used>=sizeof r->bytes) return stop(r);
    if (!r->used) {
        r->began=now;
        if (byte!=0xff && byte!=0xc3 && byte!=0xd5) return stop(r);
        r->size=byte==0xff?8:byte==0xd5?RX_PAGE:GL_META;
    }
    uint8_t *b=r->bytes;
    b[r->used++]=byte;
    if (r->used==2 && b[0]==0xd5 && byte==0x77) r->size=24;
    else if (r->used==2 && byte!=(b[0]==0xff?0x55:b[0]==0xd5?0x76:0x71)) return stop(r);
    if (r->used==3 && b[0]==0xd5 && b[1]==0x77 && byte==3) r->size=28;
    if (r->used==3 && b[0]==0xc3) {
        if (byte!=GL_STARTED && byte!=GL_PROOF) return stop(r);
        r->size=(uint16_t)gl_size(byte);
    }
    if (r->used<r->size) return true;
    enum rx_kind kind;
    if (!complete(r,&kind) || !r->deliver(r->context,kind,b,r->size)) return stop(r);
    r->used=0;
    return true;
}
