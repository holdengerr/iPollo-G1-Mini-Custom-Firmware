#include "transfer.h"
#include <unistd.h>

static const struct region *span(const struct loader_tx *t,unsigned i) {
    const struct pair_image *p=&t->image.pair;
    const struct region *v[]={&p->app_code,&p->app_data,&p->loader_code,&p->loader_data};
    return v[i];
}
bool tx_prepare(struct loader_tx *t,struct owner *o,const struct session_image *ref) {
    if (!t || t->phase!=TX_EMPTY) return false;
    t->phase=TX_FAILED;
    if (!o || o->pid!=getpid() || o->transfer || o->delivered==o->power.transition ||
        !prepare_restart(o,ref,&t->image)) return false;
    o->transfer=t;
    t->last=o->power.last;
    t->owner=o;
    t->epoch=o->power.epoch;
    t->transition=o->power.transition;
    t->session=ref->id;
    t->phase=TX_WORDS;
    return true;
}
static bool current(struct loader_tx *t) {
    const struct owner *o=t->owner;
    if (!o || o->pid!=getpid() || o->transfer!=t || !o->clock_ms || !o->bound || !o->reviewed ||
        o->power.state!=INITIALIZING || o->power.epoch!=t->epoch ||
        o->power.transition!=t->transition || o->delivered!=t->transition ||
        o->reserved_transition!=t->transition || o->reserved_session!=t->session ||
        t->image.pair.app_data.contents.data!=t->image.word) return false;
    uint64_t now=o->clock_ms(o->context);
    if (now<t->last) return false;
    t->last=now;
    return now>=o->power.last && now<o->power.deadline && now<o->power.valid_until;
}
enum tx_phase tx_step(struct loader_tx *t,send_word send,void *ctx) {
    if (!t || t->phase!=TX_WORDS) return TX_FAILED;
    t->phase=TX_FAILED;
    if (!send || !current(t) || t->region>=4) return TX_FAILED;
    const struct region *r=span(t,t->region);
    if (t->offset%4 || t->offset>=r->contents.size || r->contents.size-t->offset<4)
        return TX_FAILED;
    const unsigned char *p=r->contents.data+t->offset;
    uint32_t addr=r->address+t->offset;
    unsigned char frame[8];
    for (unsigned i=0;i<4;i++) {
        frame[i]=(unsigned char)(addr>>(24-8*i));
        frame[4+i]=p[3-i];
        if (t->region==1 && frame[4+i]!=(unsigned char)(t->session>>(24-8*i))) return TX_FAILED;
    }
    if (send(ctx,frame)!=8 || !current(t)) return TX_FAILED;
    t->offset+=4;
    if (t->offset==r->contents.size) { ++t->region; t->offset=0; }
    return t->phase=t->region==4?TX_WRITTEN:TX_WORDS;
}
struct crc_result tx_compare(const struct loader_tx *t,const struct crc_observation *obs) {
    struct crc_result r={.missing=15};
    if (!t || t->phase!=TX_WRITTEN || !obs || (obs->present&~15u)) return r;
    for (unsigned i=0;i<4;i++) {
        unsigned bit=1u<<i;
        if (!(obs->present&bit)) continue;
        r.missing&=~bit;
        if (obs->value[i]==span(t,i)->crc) r.matched|=bit;
        else r.mismatch|=bit;
    }
    return r;
}

enum tx_phase tx_receipt(struct loader_tx *t,receipt_read read_one,void *ctx) {
    if (!t || (t->phase!=TX_WRITTEN && t->phase!=TX_READING)) return TX_FAILED;
    t->phase=TX_FAILED;
    unsigned i=t->reads;
    if (i>=6 || !read_one || !current(t)) return TX_FAILED;
    uint32_t address=i==5?0x4304u:0x4304u+4*i;
    if (!read_one(ctx,address,&t->receipt[i]) || !current(t)) return TX_FAILED;
    uint32_t want=(i==0 || i==5)?t->session:span(t,i-1)->crc;
    if (t->receipt[i]!=want) return TX_FAILED;
    ++t->reads;
    return t->phase=i==5?TX_VERIFIED:TX_READING;
}
