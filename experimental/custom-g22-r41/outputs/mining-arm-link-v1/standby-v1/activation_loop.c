#include "activation.h"
#include "control.h"
#include <unistd.h>

static bool valid(const struct activation *a,const struct owner *o) {
    const struct power *p=&o->power;
    uint64_t now=o->clock_ms(o->context);
    return !a->failed && !o->pending && !o->settlement_failed && o->transfer==&a->tx &&
        a->tx.owner==o && a->generation==o->last_reset_generation &&
        p->state==INITIALIZING && !p->fault && p->epoch==a->tx.epoch &&
        p->transition==a->tx.transition && o->delivered==p->transition &&
        o->reserved_session==a->tx.session && p->observed>p->entered &&
        now>=p->last && now<p->deadline && now<p->valid_until;
}

static bool account_image(struct activation *a) {
    if (!a->rail.provider) return !a->initial.bound;
    const struct g1_issue *h=&a->stage_history;
    struct g1_issue next=*h;
    uint64_t seq;
    if (!a->staged || a->reconciled || a->rail.provider!=&a->provider || !h->bound ||
        a->tx.reads!=6 || a->receipt_transfers<68 || (a->receipt_transfers-12)%28 ||
        !g1_issue_read(&next,h->fd,getpid(),a->provider.delta,&seq) ||
        seq!=h->commands || next.total<h->total ||
        next.total-h->total!=a->receipt_transfers) return false;
    a->observed=next;
    a->reconciled=true;
    return true;
}

enum activation_result activation_turn(struct activation *a,struct control *c,
        const struct sample *fresh,bool (*released)(void *,const struct loader_tx *)) {
    struct owner *o=a?a->init.owner:NULL;
    if (!o || o->pid!=getpid() || !o->clock_ms) return ACT_TRIP;
    if (o->power.state==STOPPING || o->power.state==RUNDOWN) return ACT_STOPPED;
    if (!valid(a,o)) goto trip;
    if (fresh && (fresh->initialized || fresh->pool_ready ||
        !owner_tick(o,fresh,o->clock_ms(o->context)).initialize)) goto trip;
    /* One packet per turn. Even a successful status request yields. An empty
     * accept queue is a point-in-time observation, never a future guarantee. */
    enum control_result rc=control_poll(c,o,0);
    if (o->power.state==STOPPING || o->power.state==RUNDOWN) return ACT_STOPPED;
    if (rc==CONTROL_ERROR || !valid(a,o)) goto trip;
    if (rc!=CONTROL_CLEAR) {
        if (!activation_wait_current(a)) goto trip;
        return ACT_WAIT;
    }
    if (a->tx.phase==TX_WORDS) {
        if (activation_word(a)==TX_FAILED) goto trip;
    } else if (a->tx.phase==TX_WRITTEN && !a->boot.tx) {
        if (!activation_receipt(a,released)) goto trip;
    } else if (a->boot.tx==&a->tx && !a->boot.ready) {
        bool receipt=a->boot.receipt.trace.used<6;
        if (bridge_step(&a->boot)==G1_SENSE_FAULT) goto trip;
        unsigned words=receipt ? 1 : a->boot.sensor.trace.used;
        if ((!receipt && words!=14) || a->receipt_transfers>UINT64_MAX-2*words) goto trip;
        a->receipt_transfers+=2*words;
        if (a->boot.ready && !account_image(a)) goto trip;
    } else goto trip;
    if (!valid(a,o)) goto trip;
    return a->boot.ready?ACT_READY:ACT_PROGRESS;
trip:
    a->failed=true;
    owner_trip(o);
    return ACT_TRIP;
}

/* Poll a retained client once, then check queued peers without waiting for
 * that client. One silent peer is tolerated. A second incomplete request
 * or a sustained backlog trips instead of starving active rail supervision. */
static enum control_result active_control(struct control *c,struct owner *o,uint64_t budget) {
    if (!c) return CONTROL_ERROR;
    enum phase initial=o->power.state;
    int held=-1;
    uint64_t expires=0;
    enum control_result rc=CONTROL_ERROR;
    /* listener backlog 8, one extra queued connection, a retained peer
     * and one final empty check. No waiting, even during a status flood. */
    for (unsigned i=0;i<11;i++) {
        rc=control_poll(c,o,budget);
        if (rc!=CONTROL_BUSY || (initial!=STOPPING && o->power.state==STOPPING) ||
            o->power.state==FAULT) break;
        if (c->peer>=0) {
            if (held>=0) {
                close(c->peer);
                rc=CONTROL_ERROR;
                break;
            }
            held=c->peer;
            expires=c->expires;
            c->peer=-1;
        }
    }
    if (held>=0) {
        c->peer=held;
        c->expires=expires;
    }
    return rc;
}

enum activation_result activation_active(struct activation *a,struct control *c,
                                         const struct sample *fresh,uint64_t budget) {
    struct owner *o=a?a->init.owner:NULL;
    if (!o || o->pid!=getpid() || !o->clock_ms) return ACT_TRIP;
    struct power *p=&o->power;
    struct foreground *f=&a->worker;
    if (p->state==STOPPING || p->state==RUNDOWN) return ACT_STOPPED;
    if (o->pending!=f || !f->begun || f->ended || a->failed || f->start!=&a->init ||
        p->epoch!=a->init.epoch || p->fault || o->settlement_failed) goto trip;
    if (fresh) {
        /* Protocol readiness comes only from the owned startup and login. */
        struct sample s=*fresh;
        s.initialized=a->init.ready;
        s.pool_ready=f->authenticated;
        struct demand d=owner_tick(o,&s,o->clock_ms(o->context));
        if (d.emergency_trip || d.stop_compute) goto trip;
        a->permit=d;
        a->permit_transition=p->transition;
        a->permit_observed=p->observed;
    }
    enum control_result rc=active_control(c,o,budget);
    if (p->state==STOPPING || p->state==RUNDOWN) return ACT_STOPPED;
    uint64_t now=o->clock_ms(o->context);
    if (rc!=CONTROL_CLEAR || o->pending!=f || p->fault || now<p->last ||
        now>=p->valid_until || (p->deadline && now>=p->deadline)) goto trip;
    if (p->observed<=p->entered || a->permit_transition!=p->transition ||
        a->permit_observed!=p->observed) return ACT_WAIT;
    if ((p->state==INITIALIZING && a->init.ready) ||
        (p->state==CONNECTING && f->authenticated)) return ACT_WAIT;
    if (foreground_turn(f,a->permit)) return ACT_PROGRESS;
trip:
    a->failed=true;
    owner_trip(o);
    return ACT_TRIP;
}

static bool idle_expired(const struct power *p,uint64_t now) {
    return now<p->last || (p->valid_until && now>=p->valid_until) ||
           (p->deadline && now>=p->deadline);
}

struct demand owner_idle_turn(struct owner *o,struct control *c,const struct sample *fresh,
                              uint64_t budget) {
    const struct demand trip={.close_work=true,.maximum_fans=true,.stop_compute=true,.emergency_trip=true};
    struct demand d={.close_work=true,.maximum_fans=true};
    if (!o || !o->clock_ms || o->pid!=getpid() || o->file<0) return trip;
    struct power *p=&o->power;
    enum phase before=p->state;
    if (before==FAULT) {
        (void)control_poll(c,o,0);
        return trip;
    }
    if (!o->protection.observe || (before!=STOPPING && before!=RUNDOWN &&
        before!=STANDBY && before!=SPINUP) || idle_expired(p,o->clock_ms(o->context))) goto fail;

    /* A queued STOP must cancel automatic restart before the last rundown
     * observation can promote the owner. During spinup it invalidates the
     * sample entirely. Never reuse that observation for the new stop. */
    bool pre=before==RUNDOWN || before==SPINUP;
    if (pre) {
        enum control_result rc=active_control(c,o,0);
        if (p->state==STOPPING && rc==CONTROL_BUSY) goto stopped;
        if (rc!=CONTROL_CLEAR || p->state!=before) goto fail;
    }
    if (fresh) {
        d=owner_tick(o,fresh,o->clock_ms(o->context));
        if (d.emergency_trip) return trip;
    }
    if (!pre) {
        uint64_t start=before==STANDBY && fresh && o->reviewed ? budget : 0;
        enum control_result rc=active_control(c,o,start);
        if (rc!=CONTROL_CLEAR && !(rc==CONTROL_BUSY && p->state==STOPPING)) goto fail;
    }
    if (p->fault || o->settlement_failed || idle_expired(p,o->clock_ms(o->context))) goto fail;
    if (p->state==STOPPING) goto stopped;
    if (before!=p->state || p->observed<=p->entered) {
        d=(struct demand){.close_work=true,.maximum_fans=true};
    }
    d.settle_submissions=o->pending!=NULL || d.settle_submissions;
    return d;
stopped:
    return (struct demand){.close_work=true,.maximum_fans=true,.stop_compute=true,
                           .settle_submissions=o->pending!=NULL || d.settle_submissions};
fail:
    owner_trip(o);
    return trip;
}
