#include "boot_bridge.h"
#include "transfer.h"
#include "foreground.h"
#include "rail_provider.h"
#include <unistd.h>

#include "recovery_trace.h"

static bool record_trace(void *ctx,const struct obs_report *report) {
    struct foreground *f=ctx;
    recovery_trace(&f->recovery,&f->join,report);
    return f->record(f->record_ctx,report);
}

/* Called for each consumed reply, even when one read contains several. */
void foreground_receipt(struct native_host *h,const struct gp_receipt *r,bool accepted,bool stale) {
    if (!h || h->record!=record_trace || !h->ctx || !r) return;
    struct foreground *f=h->ctx;
    if (f->host!=h || !r->session || r->session!=f->initial.session) return;
    recovery_join_note(&f->recovery,&f->join,r->job,r->proof,
                       accepted ? RJ_ACCEPT : stale ? RJ_STALE : RJ_REJECT,r->difficulty);
}

void foreground_revoke(struct foreground *f) {
    if (!f || f->ended) return;
    f->ended=true;
    connection_cancel(&f->connector);
    if (f->begun) {
        if (f->scheduler.host) sc_end(&f->scheduler);
        else gp_disconnect(&f->host->pool);
    }
    if (f->connecting && f->pool>=0) close(f->pool);
    f->pool=-1;
    f->authenticated=false;
}
static bool snapshot(const struct native_host *h,const struct nr *r,uint64_t epoch,
                     uint64_t transition,uint32_t session,struct delivery_summary *out) {
    if (!session || !epoch || !transition || !h || !r || !h->ledger || pl_failed(h->ledger))
        return false;
    const struct gp_pool *p=&h->pool;
    unsigned count=pl_count(h->ledger);
    if (p->cursor<h->first_row || count<p->cursor) return false;
    *out=(struct delivery_summary){
        .epoch=epoch,.transition=transition,.session=session,
        .submissions=r->stats.submits,.accepted_work=p->accepted_work,
        .acks=r->stats.acks,.accepted=p->accepted,.rejected=p->rejected,
        .unknown=p->unknown,.rows=count-h->first_row,.unexamined=count-p->cursor,
        .queued=h->count,.canceled_submits=r->canceled_submits,.suppressed=r->stats.suppressed,
        .ack_attempts=r->ack_attempts,.ack_uncertain=r->ack_attempts>r->stats.acks,
        .ack_unwritten=r->gate.serial.ack_inflight && !r->drain_by && r->ack_attempts==r->stats.acks,
        .ack_inflight=r->gate.serial.ack_inflight && r->drain_by!=0};
    if (h->record==record_trace && h->ctx)
        out->recovery=((const struct foreground *)h->ctx)->recovery;
    return true;
}
bool delivery_live(const struct owner *o,struct delivery_summary *out) {
    const struct nr *r=o->reactor;
    if (!r || r->controller!=o || r->owner_epoch!=o->power.epoch || r->fault ||
        !r->gate.supervisor.host || r->gate.supervisor.host->serial.session!=o->mcu_session ||
        r->connecting<2 || o->power.state!=MINING || !o->last_started_job) return false;
    return snapshot(r->gate.supervisor.host,r,r->owner_epoch,r->connecting-1,o->mcu_session,out);
}
bool foreground_reap(struct foreground *f) {
    if (!f || !f->ended) return false;
    if (f->reaped) return !f->failed_settlement;
    if (f->connector.running)
        (void)connection_collect(&f->connector,0,0,&f->pool);
    if (f->ledger && pl_inflight(f->ledger)) {
        if (pl_collect(f->ledger)==GL_ERROR) f->failed_settlement=true;
        else pl_revoke(f->ledger);
    }
    if (f->connector.running || f->pool>=0 ||
        (f->ledger && !pl_failed(f->ledger) && pl_inflight(f->ledger))) return false;
    /* A failed append may retain pending forever. Inhibit restart and leave
     * the poisoned writer to pl_close outside the protection loop. */
    if (f->ledger && pl_failed(f->ledger)) f->failed_settlement=true;
    if (f->begun && !f->failed_settlement) {
        const struct native_host *h=f->host;
        const struct nr *r=f->start->reactor;
        struct owner *o=f->start->owner;
        if (!o || o->pending!=f || o->session_ledger!=f->ledger ||
            o->power.epoch!=f->start->epoch || o->last_delivery.transition>=f->start->transition ||
            !snapshot(h,r,f->start->epoch,f->start->transition,f->initial.session,&f->delivery) ||
            !pl_retire_session(f->ledger,h->first_row,f->initial.session))
            f->failed_settlement=true;
        else {
            o->settled_rows=pl_count(f->ledger);
            o->last_delivery=f->delivery;
        }
    }
    f->reaped=true;
    struct owner *owner=f->start?f->start->owner:NULL;
    if (owner && owner->pending==f) {
        owner->settlement_failed |= f->failed_settlement;
        owner->pending=NULL;
    }
    return !f->failed_settlement;
}
/* This detects reuse visible in this ledger only. The independent session
 * issuer must also exclude IDs from empty or separately archived ledgers. */
bool foreground_history(const struct owner *o,const struct pl_ledger *ledger,uint32_t id) {
    if (!o || !ledger || pl_failed(ledger) || pl_inflight(ledger) || !id) return false;
    if (o->session_ledger && (o->session_ledger!=ledger || !pl_session_idle(ledger))) return false;
    const struct delivery_summary *last=&o->last_delivery;
    unsigned count=pl_count(ledger);
    if (last->session && (count!=o->settled_rows || last->rows>count || id<=last->session))
        return false;
    struct pl_record row;
    for (unsigned i=0;i<count;i++)
        if (!pl_get(ledger,i,&row) || row.release!=PL_HISTORICAL ||
            /* Before reservation, a newer ledger exposes an older journal.
             * After reservation, the proposed ID must still exceed every row. */
            row.job.session>=id || row.job.session>o->highest_session ||
            (last->session && ((row.job.session==last->session)!=(i>=count-last->rows))))
            return false;
    return true;
}
static bool evidence(void *ctx,struct tg_sample *sample) {
    struct foreground *f=ctx;
    if (f->ended) return false;
    if (f->first) {
        *sample=f->initial;
        f->first=false;
    } else if (!f->source(f->source_ctx,sample)) return false;
    struct rail_actor *rail=f->start->rail;
    if (rail->provider && !rail_observed(rail->provider,sample->frame.bridge_seq,
                                         sample->frame.mailbox_idle)) return false;
#ifdef G1_RESTART_PIN
    struct boot_bridge *b=f->start->bridge;
    bool selected=f->start->reactor->gate.selected!=0;
    if (!bridge_guard(b,f->start->owner,selected) || sample->frame.hold ||
        sample->frame.thermal || sample->frame.sensor1 || (sample->frame.flags&SV_SENSOR1)) return false;
    if (!selected) {
        sample->frame.sensor1=b->sensor.bcd;
        sample->frame.thermal=b->sensor.floor_ns/1000000u;
        sample->frame.flags|=SV_SENSOR1;
    }
#endif
    uint64_t now;
    return gu_clock_ms(&now) && sample->frame.now<=now && now-sample->frame.now<=2 &&
        sample->bound_ms==20 && sample->session==f->initial.session;
}

bool foreground_begin(struct foreground *f,struct startup *a,struct native_host *h,
                      struct pl_ledger *ledger,uint64_t end,tg_source source,void *ctx,
                      bool (*record)(void *,const struct obs_report *),void *record_ctx) {
    if (!f || f->ended || f->start || !a || !a->owner || a->owner->pending || a->owner->settlement_failed || !a->uart || !a->reactor ||
        !a->rail || !source || !record || !h || !ledger) return false;
    struct owner *o=a->owner;
    const struct power *p=&o->power;
    f->start=a;
    f->pool=-1;
    f->host=h;
    f->ledger=ledger;
    f->source=source;
    f->source_ctx=ctx;
    f->record=record;
    f->record_ctx=record_ctx;
    f->first=true;
    if (o->pid!=getpid() || !o->reviewed || !o->bound || !o->clock_ms || o->reactor ||
        p->state!=INITIALIZING || p->epoch!=a->epoch || p->transition!=a->transition ||
        !a->transition || o->delivered!=a->transition || p->observed<=p->entered ||
        a->failed || a->ready || a->rail->failed || a->rail->bound ||
        a->reactor->gate.supervisor.phase!=SV_EMPTY || a->uart->reactor) goto fail;
    if (o->reserved_transition!=a->transition || !o->reserved_session ||
        o->reserved_session!=o->highest_session) goto fail;
#ifdef G1_RESTART_PIN
    if (o->reserved_ledger!=ledger || !a->bridge || a->bridge->reset_epoch!=o->last_reset_generation ||
        !bridge_claim(a->bridge,o,end) || !o->transfer || o->transfer->phase!=TX_VERIFIED || o->transfer->owner!=o ||
        o->transfer->session!=o->reserved_session || o->transfer->epoch!=p->epoch ||
        o->transfer->transition!=p->transition) goto fail;
#endif
    uint32_t expected=o->reserved_session;
    o->reserved_ledger=NULL;
    o->reserved_session=0; /* Burn before any cold-provider callback, including failed starts. */
    o->pending=f;
    o->cancel_pending=foreground_revoke;
    o->collect_pending=foreground_reap;
    if (!foreground_history(o,ledger,expected)) goto fail;
    if (!o->session_ledger) {
        if (!pl_async(ledger)) goto fail;
        o->session_ledger=ledger;
    }
    uint64_t boot=o->clock_ms(o->context);
    if (boot<p->last || boot>=p->deadline || boot>=p->valid_until ||
        !gu_current(a->uart) || !source(ctx,&f->initial) ||
        !(f->initial.frame.flags&SV_COLD) || f->initial.session!=expected ||
        !nh_open(h,ledger,f->initial.session,f->initial.frame.now,20000,record_trace,f) ||
        !tg_begin(&a->reactor->gate,h,evidence,f,10000,end,20)) goto fail;
    boot=o->clock_ms(o->context);
    if (boot<p->last || boot>=p->deadline || boot>=p->valid_until) goto fail;
    f->begun=true;
    return true;
fail:
    foreground_revoke(f);
    return false;
}

static bool settings(void *ctx,const struct bundle *b,uint64_t epoch,
                     uint64_t transition,enum phase phase) {
    struct foreground *f=ctx;
    struct pool_settings cfg;
    struct startup *a=f->start;
    struct owner *o=a->owner;
    uint64_t now;
    if (phase!=CONNECTING || epoch!=a->epoch || transition!=a->transition+1 ||
        !pool_settings_read(bundle_get(b,SETTINGS),&cfg) || !gu_clock_ms(&now)) return false;
    uint64_t boot=o->clock_ms(o->context);
    uint64_t by=o->power.deadline;
    if (by>o->power.valid_until) by=o->power.valid_until;
    if (boot<o->power.last || boot>=by || now>UINT64_MAX-500) return false;
    uint64_t cutoff=now+(by-boot<500?by-boot:500);
    if (cutoff>a->reactor->gate.supervisor.end) cutoff=a->reactor->gate.supervisor.end;
    f->pool=-1;
    f->connecting=true;
    return connection_begin(&f->connector,&cfg,epoch,transition,cutoff);
}

#ifdef G1_RESTART_PIN
static bool refresh(struct startup *a,bool final) {
    unsigned words;
    struct boot_bridge *b=a->bridge;
    if (!bridge_refresh(b,a->owner,final,final?3:a->pair,final,&words)) return false;
    return !words || !a->rail->provider ||
        rail_trace(a->rail->provider,b->fd,words,b->ceiling/1000000u);
}
#endif
static bool turn(struct foreground *f,struct demand d) {
    struct startup *a=f->start;
    struct owner *o=a->owner;
    if (!o || a->failed || d.stop_compute || d.emergency_trip ||
        o->power.epoch!=a->epoch || a->transition>UINT64_MAX-2) return false;
#ifdef G1_RESTART_PIN
    if (!bridge_guard(a->bridge,o,a->reactor->gate.selected!=0)) return false;
    if (d.initialize && !a->ready && !a->prepared_at && !a->reactor->gate.supervisor.pending &&
        !a->sent && !refresh(a,false)) return false;
#endif
    if (d.initialize && !f->connecting && !a->ready) {
        if (startup_turn(a)<0) return false;
#ifdef G1_RESTART_PIN
        if (a->ready && !refresh(a,true)) return false;
#endif
        return true;
    }
    if (!a->ready || !a->reactor || !a->rail || a->rail->failed) return false;
    struct nr *r=a->reactor;
    if (d.connect_pool && !f->authenticated && o->power.state==CONNECTING &&
        o->power.transition==a->transition+1) {
        if (!f->connecting && !owner_deliver(o,a->epoch,a->transition+1,settings,f))
            return false;
        if (f->connector.running) {
            struct nr_ops limits={.write_ms=300,.line_ms=100,.login_ms=500,.reply_ms=800,
                .ack_ms=ACTIVE_ACK_MS,.rail_ms=ACTIVE_RAIL_MS};
            enum progress rc=runtime_attach(a,&f->scheduler,&f->connector,&f->pool,limits);
            if (rc==WAITING) return true;
            if (rc!=CONNECTED) return false;
        }
        int rc=runtime_login(r,f->connector.by);
        f->authenticated=rc==1;
        return rc>=0;
    }
    if (!f->authenticated || !d.allow_work || o->power.transition!=a->transition+2 ||
        !runtime_work(o,r,d,a->rail)) return false;
    const struct receiver *rx=&r->gate.supervisor.host->serial;
    if (rx->last_started>o->last_started_job && rx->last_started==rx->issued &&
        !rx->pending && !r->drain_by && !r->gate.serial.draining &&
        !r->gate.serial.awaiting_start)
        return owner_started(o,r,a->epoch,a->transition+1);
    return true;
}

bool foreground_turn(struct foreground *f,struct demand d) {
    if (!f || !f->begun || !f->start || f->ended) return false;
    if (turn(f,d)) return true;
    if (f->start->owner && f->start->owner->pending==f) owner_trip(f->start->owner);
    foreground_revoke(f);
    return false;
}
