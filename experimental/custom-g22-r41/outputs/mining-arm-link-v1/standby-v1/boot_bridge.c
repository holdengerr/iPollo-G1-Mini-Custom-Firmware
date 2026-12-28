/* No open, bus selection, reset, retries or implicit authorization. */
#include "sense_host.c"
#include "receipt_word.inc"
#include "boot_bridge.h"

static bool permitted_bridge(struct boot_bridge *b) {
    if (!b || b->failed || !b->tx || !b->check) return false;
    const struct owner *o=b->tx->owner;
    uint64_t end=b->ceiling,now;
    if (!o || o->power.epoch!=b->tx->epoch || o->highest_session!=b->session) return false;
    uint64_t delta=o->power.transition-b->tx->transition;
    if (!b->claimed) {
        if (delta || o->reserved_session!=b->session || o->delivered!=b->tx->transition) return false;
    } else if (o->reserved_session || o->reserved_transition!=b->tx->transition ||
               (delta && !b->active) || (o->mcu_session && o->mcu_session!=b->session))
        return false;
    if (!((delta==0 && o->power.state==INITIALIZING) ||
          (delta==1 && o->power.state==CONNECTING) ||
          (delta==2 && o->power.state==MINING && o->mcu_session==b->session))) return false;
    if (o->pid!=getpid() || o->transfer!=b->tx || !o->reviewed ||
        !o->bound || o->power.fault ||
        b->tx->session!=b->session || !o->clock_ms ||
        !b->check(b->ctx,b->fd,b->reset_epoch,b->session,&end) || end>b->ceiling)
        return false;
    uint64_t boot=o->clock_ms(o->context);
    b->ceiling=end;
    if (boot<o->power.last || boot<b->tx->last || boot>=o->power.valid_until ||
        (o->power.deadline && boot>=o->power.deadline) || !stamp(&b->receipt,end,&now)) return false;
    b->tx->last=boot;
    return true;
}
static bool collect(void *ctx,uint32_t addr,uint32_t *v) {
    struct boot_bridge *b=ctx;
    return b->receipt.trace.used<6 && receipt_word(&b->receipt,addr,b->ceiling,v);
}
static bool fail_bridge(struct boot_bridge *b) {
    b->failed=true;
    b->ready=false;
    return false;
}
bool bridge_begin(struct boot_bridge *b,struct loader_tx *t,int fd,uint64_t epoch,
                  uint64_t end,continuity_fn check,void *ctx) {
    if (!b || b->failed || b->tx) return false;
    if (!t || t->phase!=TX_WRITTEN || t->reads || !epoch || fd<=2 || !end || !check)
        return fail_bridge(b);
    b->tx=t;
    b->session=t->session;
    b->fd=b->receipt.fd=fd;
    b->reset_epoch=epoch;
    b->ceiling=end;
    b->check=check;
    b->ctx=ctx;
    return permitted_bridge(b) || fail_bridge(b);
}
enum g1_sense_result bridge_step(struct boot_bridge *b) {
    if (!b) return G1_SENSE_FAULT;
    if (b->ready || !permitted_bridge(b)) goto fail;
    if (b->receipt.trace.used<6) {
        enum tx_phase p=tx_receipt(b->tx,collect,b);
        if ((p!=TX_READING && p!=TX_VERIFIED) || !permitted_bridge(b)) goto fail;
        return G1_SENSE_PRIME;
    }
    if (b->tx->phase!=TX_VERIFIED) goto fail;
    uint32_t previous=b->sensor.seq;
    uint64_t prior=b->sensor.stable_ns;
    b->sensor.last_ns=b->receipt.last_ns;
    enum g1_sense_result rc=g1_sense_take(&b->sensor,b->fd,b->reset_epoch,b->session,b->ceiling);
    b->receipt.last_ns=b->sensor.last_ns;
    if (rc==G1_SENSE_FAULT || !permitted_bridge(b)) goto fail;
    if (rc==G1_SENSE_READY) {
        if (b->sensor.phase!=1 || b->sensor.high_commands || !b->sensor.floor_ns) goto fail;
        if (!previous || previous>=b->sensor.seq || prior!=b->sensor.floor_ns ||
            prior>b->sensor.trace.begin_ns) goto fail;
        b->prime_seq=previous;
        b->ready_seq=b->sensor.seq;
        b->prime_begin_ns=prior;
        b->ready_end_ns=b->sensor.trace.end_ns;
        b->ready=true;
    }
    return rc;
fail:
    fail_bridge(b);
    return G1_SENSE_FAULT;
}
/* A control packet may yield the bus, but cannot extend the receipt window. */
bool bridge_pending_current(struct boot_bridge *b) {
    return b && ((!b->ready && !b->claimed && permitted_bridge(b)) || fail_bridge(b));
}
bool bridge_current(struct boot_bridge *b,const struct owner *o) {
    if (!b) return false;
    return (o && b->ready && b->tx && b->tx==o->transfer && b->tx->owner==o &&
        b->tx->phase==TX_VERIFIED && permitted_bridge(b) &&
        b->receipt.last_ns-b->sensor.floor_ns<=MAX_AGE_NS) || fail_bridge(b);
}

bool bridge_claim(struct boot_bridge *b,const struct owner *o,uint64_t end_ms) {
    if (!bridge_current(b,o) || b->claimed || end_ms>UINT64_MAX/1000000u) return false;
    b->trial_end=end_ms*1000000u;
    b->next_ns=b->sensor.trace.end_ns+80000000u;
    b->claimed=true;
    return true;
}
bool bridge_guard(struct boot_bridge *b,const struct owner *o,bool selected) {
    if (!b || !b->claimed || !b->ready || !b->tx || b->tx->owner!=o) return false;
    /* New permission required each time, never carry the boot read's
       ceiling forward as authorization for a later acquisition. */
    b->ceiling=b->trial_end;
    if (!permitted_bridge(b) || b->sensor.failed || !b->sensor.floor_ns ||
        (!selected && b->receipt.last_ns/1000000u-b->sensor.floor_ns/1000000u>=1000))
        return fail_bridge(b);
    return true;
}
/* Independent request accounting only. The MCU counts before reading
 * the regulator. The caller still verifies idle and validates DATA0.
 * Do not renew the thermal sample or reuse its age for these reads. */
bool bridge_confirm(struct boot_bridge *b,const struct owner *o,uint64_t completed,uint64_t by_ms) {
    if (!b) return false;
    if (!o || o->power.state!=MINING || !b->active || b->confirmed!=completed ||
        completed>0x7fffffffu-4u || (b->session>>24)!=0xa5 ||
        by_ms>UINT64_MAX/1000000u || !bridge_guard(b,o,true)) return fail_bridge(b);
    uint64_t end=by_ms*1000000u,now=b->receipt.last_ns;
    if (end>b->ceiling) end=b->ceiling;
    if (end<=now) return fail_bridge(b);
    if (end-now>10000000u) end=now+10000000u;
    struct g1_sense *t=&b->command_trace;
    *t=(struct g1_sense){.fd=b->fd,.last_ns=now,.trace.begin_ns=now};
    for (unsigned i=0;i<3;i++) {
        uint32_t value;
        unsigned k=i==1 ? SESSION : COMMANDS;
        if (!word(t,k,end,&value) ||
            value!=(i==1 ? b->session : (uint32_t)completed+4u)) return fail_bridge(b);
    }
    t->trace.end_ns=t->last_ns;
    b->receipt.last_ns=t->last_ns;
    b->ceiling=end;
    if (!permitted_bridge(b)) return fail_bridge(b);
    ++b->confirmed;
    return true;
}
bool bridge_refresh(struct boot_bridge *b,const struct owner *o,bool sent,unsigned replies,bool final,unsigned *words) {
    if (!words) return false;
    *words=0;
    if (!bridge_guard(b,o,final) || b->active || replies>3) return false;
    uint64_t now=b->receipt.last_ns;
    if (!final && now<b->next_ns) return true;
    uint64_t end=b->ceiling;
    if (end-now>10000000u) end=now+10000000u;
    b->sensor.last_ns=now;
    enum g1_sense_result rc=g1_sense_take(&b->sensor,b->fd,b->reset_epoch,b->session,end);
    b->receipt.last_ns=b->sensor.last_ns;
    b->ceiling=end;
    if (rc==G1_SENSE_FAULT || !permitted_bridge(b) ||
        b->sensor.observed_phase>(sent?3u:1u) || b->sensor.high_commands!=replies ||
        (final && (rc!=G1_SENSE_READY || b->sensor.phase!=3 || replies!=3 ||
                   b->sensor.commands!=3))) return fail_bridge(b);
    b->next_ns=b->sensor.trace.end_ns+80000000u;
    if (b->sensor.trace.used!=14) return fail_bridge(b);
    *words=b->sensor.trace.used;
    b->active=final;
    return true;
}
