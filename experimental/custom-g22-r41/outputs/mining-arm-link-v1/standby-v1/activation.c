#include "activation.h"
#include "rail_provider.h"
#include <time.h>
#include <unistd.h>
#include <string.h>

static bool current(struct activation *a,bool reserved) {
    struct owner *o=a->init.owner;
    struct gu_uart *u=a->init.uart;
    uint64_t end=a->limit_ns;
    struct timespec now;
    if (a->failed || !o || o->pid!=getpid() || o->pending || o->settlement_failed ||
        o->power.state!=INITIALIZING || o->power.epoch!=a->init.epoch ||
        o->power.transition!=a->init.transition || o->power.fault ||
        !u || u->reactor || u->fd==a->bus || !gu_current(u) ||
        !a->continuity(a->ctx,a->bus,a->generation,a->image.id,&end) ||
        end>a->limit_ns || clock_gettime(CLOCK_MONOTONIC,&now) ||
        (uint64_t)now.tv_sec*1000000000ULL+now.tv_nsec>=end) return false;
    a->limit_ns=end;
    uint64_t stamp=o->clock_ms(o->context);
    return (!reserved || (o->last_reset_generation==a->generation &&
            o->reserved_session==a->image.id && o->reserved_transition==a->init.transition)) &&
           o->power.state==INITIALIZING && o->power.transition==a->init.transition &&
           stamp>=o->power.last && stamp<o->power.valid_until && stamp<o->power.deadline;
}

bool activation_wait_current(struct activation *a) {
    if (!a || a->failed || !a->continuity) return false;
    if (!a->boot.tx) return current(a,true);
    if (a->boot.tx!=&a->tx || a->boot.claimed) return false;
    return a->boot.ready ? bridge_current(&a->boot,a->init.owner) :
                           bridge_pending_current(&a->boot);
}

static bool prepare(void *ctx,const struct bundle *bundle,uint64_t epoch,uint64_t tr,enum phase phase) {
    struct activation *a=ctx;
    return phase==INITIALIZING && epoch==a->init.epoch && tr==a->init.transition &&
           bundle==a->init.owner->bound && current(a,true) &&
           tx_prepare(&a->tx,a->init.owner,&a->image);
}

bool activation_prepare(struct activation *a,struct pl_ledger *l,const struct session_image *ref,
                        int bus,uint64_t gen,uint64_t limit,continuity_fn check,activation_send send,void *ctx) {
    if (!a || a->failed || a->generation || a->worker.start || a->tx.phase!=TX_EMPTY) return false;
    struct startup *s=&a->init;
    struct owner *o=s->owner;
    uint64_t idle;
    if (!o || !o->protection.observe || !o->protection.stop_and_cool || o->tripped ||
        !ref || !owner_session_allowed(ref->id,o->highest_session) || !o->clock_ms || !s->uart || !s->reactor || !s->tach || !s->witness ||
        (a->rail.provider && (a->rail.provider->fd!=bus || a->rail.provider->actor!=&a->rail)) ||
        !a->rail.prepare || !a->rail.issue || !a->rail.fetch || !check || !send || bus<=2 ||
        !limit || gen<=o->last_reset_generation || o->transfer || o->reactor ||
        o->reserved_session || s->ready || s->failed || a->rail.bound || a->rail.failed ||
        !foreground_history(o,l,ref->id)) goto fail;
    s->epoch=o->power.epoch;
    s->transition=o->power.transition;
    s->rail=&a->rail;
    s->bridge=&a->boot;
    a->bus=bus;
    a->image=*ref;
    a->generation=gen;
    a->limit_ns=limit;
    a->continuity=check;
    a->send=send;
    a->ctx=ctx;
    if (!current(a,false) || gu_idle(s->uart,&idle)!=1 ||
        !owner_reserve(o,s->epoch,s->transition,ref)) goto fail;
    o->last_reset_generation=gen;
    o->reserved_ledger=l;
    if (owner_deliver(o,s->epoch,s->transition,prepare,a) && current(a,true)) return true;
fail:
    a->failed=true;
    return false;
}

static int send_bound(void *ctx,const unsigned char frame[8]) {
    struct activation *a=ctx;
    if (!a->write_attempted) a->first_write_ms=a->tx.last;
    a->write_attempted=true;
    int rc=a->send(a->ctx,a->bus,a->generation,frame);
    if (rc==8) ++a->image_words;
    return rc;
}

enum tx_phase activation_word(struct activation *a) {
    if (!a || a->tx.phase!=TX_WORDS) return TX_FAILED;
    if (!current(a,true) || tx_step(&a->tx,send_bound,a)==TX_FAILED || !current(a,true)) {
        a->failed=true;
        return a->tx.phase=TX_FAILED;
    }
    /* tx_step has sampled the same owner clock after a full write.
     * Receipt reads can later change tx.last, so retain this boundary now. */
    a->last_write_ms=a->tx.last;
    return a->tx.phase;
}

/* Never call the release provider on an unexplained staging interval.
 * The pinned kernel classifies each mapped image word as UNKNOWN. */
static bool staged(struct activation *a) {
    const struct g1_issue *h=&a->initial;
    if (!a->rail.provider) return !h->bound;
    const struct pair_image *im=&a->tx.image.pair;
    uint64_t bytes=(uint64_t)im->app_code.contents.size+im->app_data.contents.size+
        im->loader_code.contents.size+im->loader_data.contents.size;
    struct g1_issue *next=&a->stage_history;
    uint64_t seq;
    if (a->staged || a->rail.provider!=&a->provider || !h->bound ||
        !bytes || bytes%4 || bytes/4!=a->image_words || a->tx.reads ||
        a->receipt_transfers || !g1_issue_read(next,h->fd,getpid(),0,&seq) ||
        seq!=h->commands || next->fs!=h->fs || next->ino!=h->ino ||
        next->probe_ns!=h->probe_ns || next->writer_changes!=h->writer_changes ||
        next->faults<h->faults || next->faults-h->faults!=a->image_words ||
        next->total<h->total || next->total-h->total!=a->image_words) return false;
    next->baseline=h->baseline;
    a->staged=true;
    return true;
}
static bool unchanged_release(struct activation *a) {
    if (!a->rail.provider) return !a->staged;
    struct g1_issue check=a->stage_history;
    uint64_t seq;
    return a->staged && g1_issue_read(&check,check.fd,getpid(),a->provider.delta,&seq) &&
        seq==a->stage_history.commands && check.total==a->stage_history.total;
}
bool activation_receipt(struct activation *a,bool (*released)(void *,const struct loader_tx *)) {
    if (!a || a->tx.phase!=TX_WRITTEN || a->boot.tx) return false;
    if (current(a,true) && released && staged(a) && current(a,true) &&
        released(a->ctx,&a->tx) && unchanged_release(a) && current(a,true) &&
        bridge_begin(&a->boot,&a->tx,a->bus,a->generation,a->limit_ns,a->continuity,a->ctx))
        return true;
    a->failed=true;
    return false;
}

bool activation_recycle(struct activation *a,struct owner *o) {
    if (!a || !o || o->pid!=getpid() || !o->bound || o->pending || o->settlement_failed ||
        o->transfer || o->reactor || o->reserved_session || o->power.fault ||
        (o->power.state!=SPINUP && o->power.state!=STANDBY) ||
        a->init.owner!=o || a->init.epoch!=o->power.epoch || !a->init.reactor ||
        !a->retired || a->failed || a->worker.connector.running ||
        !a->init.uart || a->init.uart->owned || a->init.uart->failed || a->init.uart->fd!=-1 ||
        a->generation!=o->last_reset_generation || a->tx.session!=o->highest_session ||
        a->tx.session!=o->stop.session || a->tx.owner!=o) return false;
    if (a->worker.start && (a->worker.start!=&a->init || !a->worker.reaped || !a->worker.ended ||
        a->worker.failed_settlement || a->worker.pool>=0 || a->tx.session!=o->last_delivery.session ||
        a->init.transition!=o->last_delivery.transition)) return false;
    const struct startup *s=&a->init;
    o->last_startup=(struct startup_history){
        .epoch=s->epoch,.transition=s->transition,.session=a->tx.session,
        .publication=s->publication,.sent=s->sent,.floor_ms=s->tx_floor_ms,
        .arm=s->arm_ms,.first=s->first_report_ms,.selected=s->selected_report_ms,
        .deferred=s->deferred_turns,.ready=s->ready,
        .image_words=a->image_words,.attempted=a->write_attempted,
        .write_span_ms=a->image_words && a->last_write_ms>=a->first_write_ms ?
            a->last_write_ms-a->first_write_ms : 0,
        .written=a->tx.phase==TX_WRITTEN || a->tx.phase==TX_READING || a->tx.phase==TX_VERIFIED,
        .sensor_ready=a->boot.ready,.worker_begun=a->worker.begun,
        .prime_seq=a->boot.prime_seq,.ready_seq=a->boot.ready_seq,
        .prime_begin_ns=a->boot.prime_begin_ns,.ready_end_ns=a->boot.ready_end_ns};
    memset(a->init.reactor,0,sizeof *a->init.reactor);
    memset(a,0,sizeof *a);
    return true;
}
