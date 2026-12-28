#ifndef G1_SENSOR_QUERY_H
#define G1_SENSOR_QUERY_H
#include "link.h"

/* One query at a time. It cannot start work, release a proof or feed a
 * work/rail watchdog. The only live clock assumed here is the host's. */
enum { TQ_KIND=5, TQ_TEMP_SIZE=28, TQ_EXPIRY=1000 };
struct tq_device { uint32_t request, finished, echo; };
struct tq_host {
    uint32_t session, issued, received, sequence;
    uint32_t tagged_sequence, tagged_turn, last_grant;
    uint16_t tagged_bcd;
    uint64_t now, requested, lower, received_at;
    bool failed, written;
};

static inline void tq_pack(uint8_t *p,uint32_t x) {
    p[0]=(uint8_t)(x>>24); p[1]=(uint8_t)(x>>16);
    p[2]=(uint8_t)(x>>8); p[3]=(uint8_t)x;
}
static inline uint32_t tq_word(const uint8_t *p) {
    return (uint32_t)p[0]<<24 | (uint32_t)p[1]<<16 | (uint32_t)p[2]<<8 | p[3];
}
static inline uint16_t tq_checksum(const uint8_t *p) {
    return gl_crc(p+2,GL_META-4);
}

static inline bool tq_request(struct tq_device *d,uint32_t session,const uint8_t *p,size_t n) {
    if (!d || !p || n!=GL_META) return false;
    uint32_t id=tq_word(p+8);
    if (!id || !session || d->request!=d->finished || d->request+1!=id ||
        p[0]!=0xc3 || p[1]!=0x71 || p[2]!=TQ_KIND || p[3] ||
        tq_word(p+4)!=session || tq_word(p+12)!=~id ||
        tq_checksum(p)!=((unsigned)p[16]<<8|p[17])) return false;
    d->request=id;
    return true;
}

/* Snapshot immediately before a new sensor read. Never call for a sample
 * already in flight. Another capture is forbidden until full transmission. */
static inline bool tq_capture(struct tq_device *d,uint32_t *tag) {
    if (!d || !tag || d->echo || d->request==d->finished) return false;
    *tag=d->echo=d->request;
    return true;
}
static inline bool tq_complete(struct tq_device *d,uint32_t tag) {
    if (!d || !tag || tag!=d->echo || tag!=d->request) return false;
    d->finished=tag;
    d->echo=0;
    return true;
}

/* Only the owner may call these, in delivery order. Any short write, loss of
 * supervision or receiver failure aborts the enclosing run. */
static inline bool tq_fault(struct tq_host *h) {
    h->failed=true;
    return false;
}
static inline bool tq_tick(struct tq_host *h,uint64_t now) {
    if (h->failed || !h->session || now<h->now ||
        (h->issued!=h->received && now-h->requested>=TQ_EXPIRY) ||
        (h->received && now-h->lower>=TQ_EXPIRY)) return tq_fault(h);
    h->now=now;
    return true;
}
static inline bool tq_issue(struct tq_host *h,uint64_t now,uint8_t p[GL_META]) {
    if (!p || !h->sequence || h->sequence==UINT32_MAX || !tq_tick(h,now) || h->issued!=h->received || h->issued==UINT32_MAX)
        return tq_fault(h);
    h->written=false;
    ++h->issued;
    h->requested=now; /* before writing byte zero */
    p[0]=0xc3; p[1]=0x71; p[2]=TQ_KIND; p[3]=0;
    tq_pack(p+4,h->session); tq_pack(p+8,h->issued); tq_pack(p+12,~h->issued);
    uint16_t c=tq_checksum(p);
    p[16]=(uint8_t)(c>>8); p[17]=(uint8_t)c;
    return true;
}

/* The owner processes no input callbacks during a serialized write. */
static inline bool tq_written(struct tq_host *h,uint64_t now,size_t bytes) {
    if (!tq_tick(h,now) || h->written || h->received==h->issued || bytes!=GL_META)
        return tq_fault(h);
    h->written=true;
    return true;
}
/* A valid tick alone never confers evidence, including during startup. */
static inline bool tq_observed(struct tq_host *h,uint64_t now) {
    return tq_tick(h,now) && h->received!=0;
}

/* Additional wire checks for the standalone extension. The external receiver
 * still owns ordering against prior turns, independent freshness and stops. */
static inline bool tq_thermal_frame(const uint8_t *p,size_t n) {
    if (!p || (n!=24 && n!=TQ_TEMP_SIZE)) return false;
    if (tq_word(p)!=(n==24 ? UINT32_C(0xd5770101) : UINT32_C(0xd5770301)) ||
        gl_crc(p+2,n-4)!=((uint16_t)p[n-2]<<8 | p[n-1])) return false;
    uint32_t at=tq_word(p+12), sent=tq_word(p+16);
    uint16_t bcd=(uint16_t)((uint16_t)p[20]<<8 | p[21]);
    if (!bcd || bcd>=0x1951 || sent>=UINT32_C(0x40000000) ||
        at>sent || sent-at>=1024 || (sent&63)!=1 ||
        (tq_word(p+8)==1 && at!=0)) return false;
    for (unsigned i=0;i<16;i+=4) if (((bcd>>i)&15)>9) return false;
    return true;
}

/* Call only from the receiver's validated complete thermal callback. An
 * ordinary untagged sample participates in ordering but grants no time. */
static inline bool tq_sample(struct tq_host *h,uint64_t now,const uint8_t *p,size_t n) {
    if (!tq_tick(h,now) || !tq_thermal_frame(p,n) ||
        tq_word(p+4)!=h->session || h->sequence==UINT32_MAX ||
        tq_word(p+8)!=h->sequence+1) return tq_fault(h);
    if (h->sequence && tq_word(p+12)<=h->last_grant) return tq_fault(h);
    h->last_grant=tq_word(p+16);
    ++h->sequence;
    if (n==24) return true;
    if (!h->written || h->received==h->issued || tq_word(p+22)!=h->issued) return tq_fault(h);
    h->tagged_sequence=h->sequence;
    h->tagged_turn=tq_word(p+12);
    h->tagged_bcd=(uint16_t)((uint16_t)p[20]<<8 | p[21]);
    h->lower=h->requested;
    h->received_at=now;
    h->received=h->issued;
    return true;
}
#endif
