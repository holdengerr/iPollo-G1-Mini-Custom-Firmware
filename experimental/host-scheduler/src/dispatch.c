#include "dispatch.h"
#include <string.h>

static bool stop(struct dispatch *d)
{
    d->transport.host->failed=true;
    gp_disconnect(&d->transport.host->pool);
    return false;
}

bool sd_init(struct dispatch *d,const struct output *o,struct scheduler *s,
             uint32_t ack_ms,uint32_t rail_ms)
{
    if (!d || !o || !o->host || !o->clock || !o->emit || !o->permitted ||
        !s || s->host!=o->host || !ack_ms || !rail_ms) return false;
    *d=(struct dispatch){.transport=*o,.schedule=s,.ack_ms=ack_ms,.rail_ms=rail_ms};
    return sd_tick(d);
}

bool sd_tick(struct dispatch *d)
{
    struct output *o=&d->transport;
    struct native_host *h=o->host;
    if (!o->permitted(o->ctx)) return stop(d);
    uint64_t now=o->clock(o->ctx);
    const struct scheduler *s=d->schedule;
    if (now<d->last || !h->armed || !h->checked ||
        !h->pool.pool || !nh_read(h,NULL,0,now) || pl_failed(h->ledger) ||
        (d->core_due && now>=d->rail_by) ||
        (d->core_active && now>=d->rail_limit) ||
        s->connection!=h->pool.pool ||
        (s->current.assignment && now>=s->end_ms) ||
        (d->awaiting_start && now>=d->start_by) ||
        (d->ack_by && now>=d->ack_by)) return stop(d);
    d->last=now;
    if (h->count && !d->ack_by) {
        if (now>UINT64_MAX-d->ack_ms) return stop(d);
        d->ack_by=now+d->ack_ms;
    }
    if (h->serial.issued!=h->host.link.issued ||
        h->serial.last_started!=h->host.link.started ||
        (d->awaiting_start && d->awaiting_start!=h->serial.issued)) return stop(d);
    if (d->awaiting_start && h->serial.last_started==d->awaiting_start)
        d->awaiting_start=0;
    if (!d->awaiting_start && h->serial.last_started!=h->serial.issued) return stop(d);
    return true;
}

bool sd_due(struct dispatch *d,uint64_t by)
{
    if (!sd_tick(d) || by<=d->last || d->core_due || d->core_active) return stop(d);
    d->core_due=true;
    d->rail_by=by;
    return true;
}

bool sd_drain(struct dispatch *d)
{
    if (!sd_tick(d) || !d->draining) return stop(d);
    d->draining=false;
    if (d->ack_inflight && !d->transport.host->count) d->ack_by=0;
    d->ack_inflight=false;
    return true;
}

int sd_core(struct dispatch *d,bool mailbox_idle)
{
    if (!sd_tick(d)) return SD_ERROR;
    if (!mailbox_idle) {stop(d);return SD_ERROR;}
    if (!d->core_due || d->draining || d->awaiting_start) return SD_WAIT;
    if (d->last>UINT64_MAX-d->rail_ms) {stop(d);return SD_ERROR;}
    d->core_active=true;
    d->core_due=false;
    d->rail_start=d->last;
    d->rail_limit=d->last+d->rail_ms;
    return SD_OK;
}

bool sd_complete(struct dispatch *d,uint64_t reply,uint64_t tach,const uint32_t rpm[4],uint32_t mv,bool control)
{
    if (!sd_tick(d) || !d->core_active ||
        !nh_health(d->transport.host,d->last,d->rail_start,reply,tach,rpm,mv,control))
        return stop(d);
    d->core_active=false;
    return true;
}

bool sd_reconnect(struct dispatch *d,uint64_t connection)
{
    if (!sd_tick(d)) return false;
    sc_end(d->schedule);
    if (!sc_begin(d->schedule,connection)) return stop(d);
    return sd_tick(d);
}

static uint64_t stamp(void *ctx)
{
    struct dispatch *d=ctx;
    return d->transport.clock(d->transport.ctx);
}

static bool allowed(void *ctx)
{
    struct dispatch *d=ctx;
    return sd_tick(d) && !d->core_due && !d->core_active && !d->draining;
}

static bool send_one(void *ctx,enum output_kind kind,const void *data,size_t n)
{
    struct dispatch *d=ctx;
    if (!allowed(d) || (kind!=OUT_JOB && kind!=OUT_ACK)) return false;
    d->draining=true;
    d->ack_inflight=kind==OUT_ACK;
    return d->transport.emit(d->transport.ctx,kind,data,n);
}

/* A clean notification has already invalidated all receipts from the old
 * epoch. Launch it on the next permissible serial grant, even if the prior
 * result is still syncing. That result keeps its original ACK deadline. */
bool sd_replace(const struct dispatch *d)
{
    const struct native_host *h=d->transport.host;
    return h->count && d->schedule->waiting_job && !h->host.height &&
           !d->awaiting_start && pl_inflight(h->ledger);
}

int sd_write(struct dispatch *d,const uint8_t refresh_seed[8])
{
    if (!sd_tick(d)) return SD_ERROR;
    if (d->draining || d->core_active || d->core_due) return SD_WAIT;
    struct output guarded={d->transport.host,d,stamp,allowed,send_one};
    if (d->transport.host->count && !sd_replace(d)) {
        int rc=out_result(&guarded);
        if (!d->ack_inflight && !d->transport.host->count) d->ack_by=0;
        return rc;
    }
    if (d->awaiting_start) return SD_WAIT;
    struct native_host *h=d->transport.host;
    uint8_t job[GL_JOB_SIZE];
    int rc=sc_timer(d->schedule,d->last,refresh_seed,job);
    if (rc==SC_WAIT) return SD_WAIT;
    if (rc!=SC_ISSUE || d->last>UINT64_MAX-h->serial.gap) {
        stop(d);
        return SD_ERROR;
    }
    /* Single owner, no receive or reactor turn between binding and emit.
     * An uncertain write is terminal. Never recycle its generation. */
    d->awaiting_start=h->host.link.issued;
    d->start_by=d->last+h->serial.gap;
    if (!out_job(&guarded,job)) return SD_ERROR;
    return SD_OK;
}
