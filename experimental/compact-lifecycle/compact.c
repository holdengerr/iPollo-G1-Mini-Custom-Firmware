#include "compact.h"

static void put16(uint8_t *p,uint16_t v)
{
    p[0]=(uint8_t)(v>>8);
    p[1]=(uint8_t)v;
}

static void put32(uint8_t *p,uint32_t v)
{
    put16(p,(uint16_t)(v>>16));
    put16(p+2,(uint16_t)v);
}

static uint16_t checksum(const uint8_t *p)
{
    uint16_t c=0;
    for (unsigned i=0;i<CL_BYTES-2;i++) {
        unsigned x=(c>>8)^p[i];
        x^=x>>4;
        c=(uint16_t)((c<<8)^(x<<12)^(x<<5)^x);
    }
    return c;
}

bool cl_init(struct cl_mail *m,uint32_t generation)
{
    if (!m) return false;
    ll_init(&m->active,generation);
    m->waiting.serial=0;
    return !m->active.fault;
}

enum cl_store cl_capture(struct cl_mail *m,unsigned reason)
{
    if (!m || reason>LL_MODE || m->active.serial==UINT32_MAX ||
        m->active.generation==LL_UNKNOWN) return CL_STOP;
    bool lost=m->waiting.serial!=0;
    if (reason==LL_OPEN) ll_snapshot(&m->active,&m->waiting);
    else ll_close(&m->active,reason,&m->waiting);
    return lost ? CL_REPLACED : CL_STORED;
}

/* Explicit offsets in the 40-byte payload, independent of native endian. */
#define WORDS(X) X(0,generation) X(4,serial) X(8,polls)
#define HALVES(X) X(12,positive) X(14,extracted) X(16,enqueued) X(18,first_tx) \
    X(20,retries) X(22,ack_sent) X(24,ack_unsent) X(26,origin_unknown) X(28,origin_other)
#define BYTES(X) X(30,peak) X(31,pending) X(32,fault) X(33,ready) X(34,staged) \
    X(35,tx) X(36,closed) X(37,reset_reason) X(38,clear_sent) X(39,clear_unsent)

bool cl_take(struct cl_mail *m,uint32_t session,uint8_t frame[CL_BYTES])
{
    if (!m || !session || !frame || !m->waiting.serial) return false;
    put16(frame,0xd578u); /* fixed-length compact diagnostic v1 */
    put32(frame+2,session);
    const struct ll *r=&m->waiting;
    uint8_t *p=frame+6;
#define W(i,f) put32(p+i,r->f);
#define H(i,f) put16(p+i,r->f);
#define B(i,f) p[i]=r->f;
    WORDS(W) HALVES(H) BYTES(B)
#undef W
#undef H
#undef B
    put16(frame+CL_BYTES-2,checksum(frame));
    m->waiting.serial=0;
    return true;
}

#ifndef CL_TX_ONLY
#include <string.h>
static uint16_t get16(const uint8_t *p) { return (uint16_t)((unsigned)p[0]<<8|p[1]); }
static uint32_t get32(const uint8_t *p) { return (uint32_t)get16(p)<<16|get16(p+2); }

static bool valid(const struct ll *r)
{
    if (!r->serial || r->generation==LL_UNKNOWN || r->closed>1 ||
        r->reset_reason>LL_MODE || !!r->reset_reason!=r->closed ||
        r->ready>1 || r->tx>1 || r->staged>1 || r->fault>CG_INDEX ||
        r->peak>LL_CAPACITY || r->pending>r->peak || r->peak>r->enqueued ||
        (!!r->peak!=!!r->enqueued) || r->positive>r->polls ||
        r->extracted+r->ready>r->positive || r->enqueued+r->staged!=r->extracted ||
        r->origin_unknown+r->origin_other>r->extracted ||
        (r->retries && !r->first_tx) || r->first_tx<r->ack_sent ||
        r->first_tx-r->ack_sent>1) return false;
    unsigned cleared=r->clear_sent+r->clear_unsent;
    /* READY at capacity latches CG_FULL before any additional copy. */
    if (!r->fault && r->ready && r->pending+cleared==LL_CAPACITY) return false;
    unsigned sent=r->first_tx-r->ack_sent;
    if (r->enqueued!=r->ack_sent+r->ack_unsent+cleared+r->pending) return false;
    if (r->fault || !r->closed) {
        if (cleared || sent>r->pending) return false;
    } else if (r->pending || cleared>r->peak || sent!=r->clear_sent) return false;
    return r->fault || (!r->tx && !r->staged);
}

static bool cumulative(const struct ll *a,const struct ll *b)
{
    if (a->fault && a->fault!=b->fault) return false;
    if (b->polls<a->polls || b->peak<a->peak) return false;
#define NONDECREASING(i,f) if (b->f<a->f) return false;
    HALVES(NONDECREASING)
#undef NONDECREASING
    unsigned pos=b->positive-a->positive, ex=b->extracted-a->extracted;
    /* Only an extraction or a negative poll can clear a high READY. */
    if (!ex && pos==b->polls-a->polls && b->ready!=(a->ready || pos)) return false;
    unsigned origins=(b->origin_other-a->origin_other)+(b->origin_unknown-a->origin_unknown);
    /* An already sent head cannot retire as unsent. A retry requires a
     * head outstanding at entry or a first send in this interval. */
    bool outstanding=a->first_tx!=a->ack_sent;
    if (outstanding && b->ack_unsent>a->ack_unsent && b->ack_sent==a->ack_sent)
        return false;
    if (!outstanding && b->first_tx==a->first_tx && b->retries>a->retries)
        return false;
    unsigned max_depth=a->pending+(b->enqueued-a->enqueued);
    return pos<=b->polls-a->polls && ex+b->ready<=pos+a->ready && origins<=ex &&
           (b->peak==a->peak || b->peak<=max_depth);
}

static void sum(struct cl_totals *t,const struct ll *r)
{
    ++t->segments;
    t->polls+=r->polls;
#define ADD(i,f) t->f+=r->f;
    HALVES(ADD)
#undef ADD
    t->clear_sent+=r->clear_sent;
    t->clear_unsent+=r->clear_unsent;
    if (r->peak>t->peak) t->peak=r->peak;
}

bool cl_begin(struct cl_reader *d,uint32_t session,uint32_t initial_generation)
{
    if (!d || !session || initial_generation==LL_UNKNOWN) return false;
    *d=(struct cl_reader){.session=session,.expected=initial_generation};
    return true;
}

enum cl_result cl_read(struct cl_reader *d,const uint8_t *frame,size_t n)
{
    if (!d || !d->session || d->finished) return CL_INVALID;
    if (!frame || n!=CL_BYTES || get16(frame)!=0xd578u ||
        get32(frame+2)!=d->session || get16(frame+CL_BYTES-2)!=checksum(frame)) goto bad;
    struct ll row;
    const uint8_t *p=frame+6;
#define W(i,f) row.f=get32(p+i);
#define H(i,f) row.f=get16(p+i);
#define B(i,f) row.f=p[i];
    WORDS(W) HALVES(H) BYTES(B)
#undef W
#undef H
#undef B
    if (!valid(&row) || row.serial<d->last.serial) goto bad;
    if (row.serial==d->last.serial) {
        if (memcmp(&row,&d->last,sizeof row)) goto bad;
        ++d->repeated;
        return CL_REPEAT;
    }
    uint32_t holes=row.serial-d->last.serial-1;
    /* Each absent snapshot might be a reset, even at the same generation. */
    if (row.generation<d->expected || row.generation-d->expected>holes) goto bad;
    if (!holes && d->last.serial && !d->last.closed && !cumulative(&d->last,&row)) goto bad;
    d->missing+=holes;
    d->blind=d->blind || holes || row.fault;
    d->last=row;
    d->expected=row.generation+(row.reset_reason==LL_WORK);
    if (!row.closed) return d->blind?CL_CENSORED:CL_OPEN;
    bool blind=d->blind;
    d->blind=false;
    if (blind) { ++d->censored; return CL_CENSORED; }
    sum(&d->reason[row.reset_reason],&row);
    return CL_CLOSED;
bad:
    ++d->invalid;
    return CL_INVALID;
}

bool cl_finish(struct cl_reader *d,uint32_t high_water)
{
    if (!d || !d->session || d->finished || high_water<d->last.serial) return false;
    d->finished=true;
    d->missing+=high_water-d->last.serial;
    d->partial=high_water!=d->last.serial || !d->last.closed;
    return true;
}
#endif
