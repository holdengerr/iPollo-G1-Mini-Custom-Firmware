#define _GNU_SOURCE
#include "device.h"
#include "sd_initial.h"
#include "worker_pulse.h"
#include <unistd.h>
#include <errno.h>
#include <time.h>
#include "cold_command.inc"

/* One separately granted pointer/read pair establishes writer attribution.
 * Zero is necessary but never supplies independent post-load idle evidence. */
static bool claim_writer(struct device *v,struct activation *a,const struct g1_issue *h) {
    uint64_t begin,end,after,seq;
    if (!v->command_grant || v->retained.bound || v->cold_attempted ||
        (h->total ? h->owner<=0 : !sd_empty_history(h)) || h->total>UINT64_MAX-2 ||
        h->writer_changes==UINT64_MAX || !mark(0,UINT64_MAX-10000000u,&begin)) return false;
    v->cold_attempted=true;
    end=begin+10000000u;
    if (end>v->receipt_end_ns) end=v->receipt_end_ns;
    uint64_t cap=end;
    if (!v->command_grant(v->bus_ctx,v->generation,v->image.id,v->bus,&cap) ||
        cap>end || cap<=begin || !v->held_io.current(v->held_io.ctx,v->bus) ||
        !read_command(v->bus,&v->cold_command,begin,cap)) return false;
    struct g1_issue next={0};
    if (!g1_issue_read(&next,h->fd,getpid(),0,&seq) || seq!=h->commands ||
        !sd_first_pair(h,&next,getpid()) ||
        !v->held_io.current(v->held_io.ctx,v->bus) ||
        !mark(v->cold_command.end_ns,cap,&after)) return false;
    next.baseline=h->baseline;
    a->initial=next;
    return true;
}

/* A historical TGID can have been recycled. Only a retirement from this
 * worker proves same-process continuity. Never turn a collision into a probe. */
static bool writer_eligible(const struct device *v) {
    if (v->rail_interrupted) return false;
    if (v->retained.bound)
        return !v->retained.failed && v->retained.owner==getpid() && v->rail_guard;
    const struct g1_issue *h=v->rail_history;
    if (!h) return !v->rail_guard;
    return v->rail_guard && v->command_grant && !v->cold_attempted &&
        h->bound && !h->failed && (h->total ? h->owner>0 : sd_empty_history(h)) &&
        h->owner!=getpid() && h->commands>=h->baseline && h->commands<=h->total;
}

/* The selected SD kernel counts each eight-byte mapped loader word
 * as UNKNOWN once. An unsuccessful transfer adds another fault. Only
 * accept the exact interval accounted by tx_step and bridge_step. */
static bool attach_rails(struct device *v,struct activation *a) {
    if (!writer_eligible(v)) return false;
    const struct g1_issue *h=v->retained.bound ? &v->retained : v->rail_history;
    if (!h && !v->rail_guard) return !a->rail.provider;
    if (!h || !v->rail_guard || !h->bound || h->failed || (h->total ? h->owner<=0 : !sd_empty_history(h)) ||
        h->commands<h->baseline || h->fd==v->bus || h->fd==v->held_fd ||
        !v->held_io.current(v->held_io.ctx,v->bus)) return false;
    a->initial=*h;
    uint64_t seq;
    if (!h->total) {
        if (v->retained.bound || !sd_empty_read(h)) return false;
    } else if (!g1_issue_read(&a->initial,h->fd,h->owner,h->commands-h->baseline,&seq) ||
        seq!=h->commands || a->initial.total!=h->total) return false;
    if (!v->retained.bound && !claim_writer(v,a,h)) return false;
    a->observed=a->initial;
    if (!rail_bind(&a->provider,&a->rail,v->bus,&a->observed,v->rail_guard)) return false;
    if (v->pulse && v->pulse->slot) {
        a->provider.sink=&v->pulse->slot->diagnostic;
        a->provider.epoch=v->owner->power.epoch;
        a->provider.generation=v->generation;
        a->provider.session=v->image.id;
    }
    return true;
}
/* Permission can change while control requests delay foreground entry.
 * Recheck the exact accepted endpoint, including intervening accesses. */
static bool receipt_current(struct activation *a) {
    if (!a->rail.provider) return !a->initial.bound;
    struct g1_issue check=a->observed;
    uint64_t seq;
    return a->reconciled && check.bound && a->rail.provider==&a->provider &&
        g1_issue_read(&check,check.fd,getpid(),a->provider.delta,&seq) &&
        seq==a->observed.commands && check.total==a->observed.total;
}

static bool release_handles(struct device *v,struct owner *o) {
    struct activation *a=v->slot;
    if (!a || v->owner!=o || o->custody!=v || o->pending || o->settlement_failed ||
        o->transfer || o->reactor || o->tripped || a->retired || a->failed ||
        a->init.owner!=o || a->tx.owner!=o || a->tx.epoch!=o->power.epoch ||
        a->tx.session!=o->stop.session || a->tx.session!=o->highest_session ||
        a->generation!=o->last_reset_generation || a->bus!=v->bus ||
        !v->held_io.release || !a->init.uart || a->init.uart!=v->held_uart ||
        a->init.uart->fd!=v->held_fd || !gu_current(a->init.uart)) return false;
    if (a->worker.start && (!a->worker.reaped || a->worker.failed_settlement ||
        a->worker.connector.running || a->worker.pool>=0)) return false;
    if (a->write_attempted && (a->tx.phase!=TX_VERIFIED || !a->boot.ready)) {
        uint64_t witnessed=0;
        if (!v->held_io.recovered || !v->held_io.recovered(v->held_io.ctx,&a->tx,&o->stop,&witnessed) ||
            witnessed<=o->stop_sent || witnessed>o->last_idle) return false;
    }
    uint64_t now=o->clock_ms(o->context);
    if (now<o->power.last || now>=o->power.valid_until ||
        (o->power.deadline && now>=o->power.deadline)) return false;
    struct g1_issue final={0};
    if (a->initial.bound) {
        /* Never let incomplete accounting prevent release or become the
         * basis for another activation. */
        v->rail_interrupted=true;
        struct g1_issue check=a->observed;
        uint64_t seq;
        if (a->reconciled && !a->provider.failed && !a->rail.failed &&
            a->provider.attempt.bus.phase==CB_RESULT && a->provider.attempt.bus.idle_observed &&
            a->provider.fd==v->bus && v->held_io.current(v->held_io.ctx,v->bus) &&
            check.bound && a->provider.history==&a->observed &&
            g1_issue_read(&check,a->initial.fd,getpid(),a->provider.delta,&seq) &&
            seq==a->observed.commands && check.total==a->observed.total) final=check;
    }
    if (!v->held_io.release(v->held_io.ctx,v->held_uart,&v->bus) || v->bus!=-1 ||
        a->init.uart->fd!=-1 || a->init.uart->owned || a->init.uart->failed) return false;
    a->retired=true;
    if (final.bound) {
        v->retained=final;
        v->rail_interrupted=false;
    }
    v->held_io=(struct device_io){0};
    v->held_uart=NULL;
    v->held_fd=-1;
    return true;
}

/* Independent load and rail observations must already have permitted
 * RUNDOWN. Retain the journal reservation until cooling is witnessed. */
bool device_handoff(struct device *v) {
    struct owner *o=v?v->owner:NULL;
    struct activation *a=v?v->slot:NULL;
    if (!o || !a || o->pid!=getpid() || o->power.state!=RUNDOWN ||
        o->power.restart || o->power.fault || !o->stop_sent ||
        o->last_idle<=o->stop_sent || !o->stop.session ||
        o->stop.epoch!=o->power.epoch || o->stop.transition+1!=o->power.transition ||
        a->tx.phase!=TX_VERIFIED || !a->boot.ready ||
        !a->worker.begun || !a->worker.reaped) return false;
    return release_handles(v,o);
}

static bool retire(struct device *v,struct owner *o) {
    if (!v || !o || !v->slot || o->custody!=v || v->owner!=o) return false;
    if (!v->slot->retired && !release_handles(v,o)) return false;
    return v->bus==-1 && !v->held_uart && activation_recycle(v->slot,o);
}

static bool live(const struct owner *o) {
    const struct power *p=&o->power;
    uint64_t now=o->clock_ms(o->context);
    return !o->tripped && !o->settlement_failed && !p->fault && now>=p->last &&
           now<p->deadline && now<p->valid_until && p->state==INITIALIZING;
}

enum activation_result device_step(struct device *v,const struct sample *fresh,struct demand *out) {
    struct owner *o=v?v->owner:NULL;
    struct activation *a=v?v->slot:NULL;
    enum activation_result rc;
    struct demand d={.close_work=true,.maximum_fans=true};
    if (!o || o->pid!=getpid() || !o->clock_ms) goto trip;
    if (!out || !a || !v->control || !o->protection.observe || !o->protection.stop_and_cool ||
        !o->protection.trip_and_cool) goto trip;
    switch (o->power.state) {
    case STOPPING: case RUNDOWN: case STANDBY: case SPINUP: case FAULT:
        *out=owner_idle_turn(o,v->control,fresh,v->start_budget_ms);
        if (out->emergency_trip) return ACT_TRIP;
        if (v->pulse && !pulse_publish(v->pulse)) goto trip;
        return out->stop_compute?ACT_STOPPED:ACT_WAIT;
    case INITIALIZING: case CONNECTING: case MINING: break;
    default: goto trip;
    }
    if (a->failed || a->init.owner!=o || !v->host || !v->ledger ||
        !v->source || !v->record || !v->released || !v->send || !v->continuity ||
        !v->trial_end_ms || !v->receipt_end_ns || !v->generation) goto trip;
    if (a->generation && (o->custody!=v || !v->held_uart || v->held_uart!=a->init.uart ||
        v->held_fd!=v->held_uart->fd || v->generation!=a->generation || v->bus!=a->bus ||
        (a->initial.bound && (a->rail.provider!=&a->provider || a->provider.fd!=v->bus ||
          a->provider.lease!=v->rail_guard || a->provider.history!=&a->observed)) ||
        v->bus_ctx!=a->ctx || v->continuity!=a->continuity || v->send!=a->send ||
        v->image.id!=a->image.id || !v->held_io.current ||
        !v->held_io.current(v->held_io.ctx,v->bus))) goto trip;
    if (a->worker.begun) {
        if (v->host!=a->worker.host || v->ledger!=a->worker.ledger) goto trip;
        rc=activation_active(a,v->control,fresh,v->start_budget_ms);
        if (rc==ACT_PROGRESS) d=a->permit;
    } else if (a->tx.phase!=TX_EMPTY && !a->boot.ready) {
        if (o->reserved_ledger!=v->ledger) goto trip;
        rc=activation_turn(a,v->control,fresh,v->released);
    } else {
        /* Both boundaries must service control even if the sample source has
         * no newer observation. Expired evidence cannot be renewed here. */
        if (!live(o) || o->pending || !o->reviewed || !o->bound) goto trip;
        if (fresh && (fresh->initialized || fresh->pool_ready ||
            !owner_tick(o,fresh,o->clock_ms(o->context)).initialize)) goto trip;
        enum control_result c=control_poll(v->control,o,0);
        if (o->power.state==STOPPING) rc=ACT_STOPPED;
        else if (c==CONTROL_ERROR || !live(o)) goto trip;
        else if (c!=CONTROL_CLEAR || o->power.observed<=o->power.entered) {
            if (a->tx.phase!=TX_EMPTY && !activation_wait_current(a)) goto trip;
            rc=ACT_WAIT;
        }
        else if (a->tx.phase==TX_EMPTY) {
            if (o->custody || !a->init.uart || !v->io.acquire || !v->io.release || !v->io.current ||
                !v->io.recovered || v->bus!=-1 || a->init.uart->owned || a->init.uart->fd!=-1 ||
                a->init.uart->failed || !foreground_history(o,v->ledger,v->image.id) ||
                !owner_session_allowed(v->image.id,o->highest_session) ||
                v->generation<=o->last_reset_generation) goto trip;
            if (!writer_eligible(v) || !v->io.grant) goto trip;
            int grant=v->io.grant(v->io.ctx,v->generation,v->image.id);
            if (!grant) {
                if (v->pulse && !pulse_publish(v->pulse)) goto trip;
                *out=d;
                return ACT_WAIT;
            }
            if (grant!=1 || !live(o)) goto trip;
            o->custody=v;
            o->retire=retire;
            v->held_io=v->io;
            v->held_uart=a->init.uart;
            if (!v->held_io.acquire(v->held_io.ctx,v->held_uart,&v->bus,v->generation,v->image.id) ||
                !live(o) || v->held_uart!=a->init.uart || v->held_uart->fd<0) goto trip;
            v->held_fd=v->held_uart->fd;
            if (!attach_rails(v,a) || !live(o) || !activation_prepare(a,v->ledger,&v->image,v->bus,v->generation,
                v->receipt_end_ns,v->continuity,v->send,v->bus_ctx)) goto trip;
            rc=ACT_PROGRESS;
        } else {
            if (a->tx.phase!=TX_VERIFIED || a->boot.tx!=&a->tx || !a->boot.ready ||
                a->boot.claimed || o->reserved_ledger!=v->ledger ||
                !receipt_current(a) || !live(o) || !foreground_begin(&a->worker,&a->init,v->host,v->ledger,v->trial_end_ms,
                                  v->source,v->source_ctx,v->record,v->record_ctx)) goto trip;
            rc=ACT_PROGRESS;
        }
    }
    if (rc==ACT_TRIP) goto trip;
    if (rc==ACT_STOPPED) d.stop_compute=true;
    if (v->pulse && !pulse_publish(v->pulse)) goto trip;
    *out=d;
    return rc;
trip:
    if (o && o->pid==getpid()) owner_trip(o);
    if (out) *out=(struct demand){.close_work=true,.maximum_fans=true,.stop_compute=true,.emergency_trip=true};
    return ACT_TRIP;
}
