#include <stddef.h>
#include "rail_service.h"
#include "rail_provider.h"
#include "boot_bridge.h"
#include "rail_split.h"
#include "owner.h"
#include "uart_linux.h"

static bool issue(void *ctx,uint32_t word) {
    struct rail_actor *a=ctx;
    return owner_permits(a->bound) && a->issue(rail_context(a),word);
}
#ifdef G1_RESTART_PIN
bool rail_confirm_result(struct rail_provider *p,struct boot_bridge *b,const struct owner *o,
                         uint64_t completed,uint64_t by) {
    if (!p) return bridge_confirm(b,o,completed,by);
    if (p->failed || !b || b->fd!=p->fd || p->attempt.bus.phase!=CB_RESULT)
        return rail_confirmation_failed(p,NULL,0,0);
    /* A new continuity observation may shorten, never reopen the fetch lease. */
    if (by>p->attempt.absolute_end_ms) by=p->attempt.absolute_end_ms;
    b->command_trace.trace.used=0;
    if (!bridge_confirm(b,o,completed,by) || b->command_trace.trace.used!=3)
        return rail_confirmation_failed(p,&b->command_trace,completed,b->session);
    return rail_trace(p,b->fd,3,b->ceiling/1000000u);
}
#endif
static bool fetch(void *ctx,uint32_t *word) {
    struct rail_actor *a=ctx;
    if (!owner_permits(a->bound) || !a->fetch(rail_context(a),word)) return false;
#ifdef G1_RESTART_PIN
    if (*word!=0x24040000u && *word!=0x23040000u) return false;
    const struct nr *r=a->bound;
    const struct dispatch *d=&r->gate.serial;
    uint64_t by=rail_reply_by(d);
    if (!owner_permits(r) || !rail_confirm_result(a->provider,r->output_bridge,
            r->controller,a->completed,by)) return false;
#endif
    return owner_permits(a->bound);
}

/* Active portion of the tagged worker only. Never sleep in the reactor.
 * A false return requires the outer owner to trip, not retry. */
static bool service(struct nr *r,struct rail_actor *a) {
    if (!owner_permits(r) || !a->prepare || !a->issue || !a->fetch ||
        (a->bound && a->bound!=r)) return false;
    struct tg *g=&r->gate;
    struct sv *s=&g->supervisor;
    struct dispatch *d=&g->serial;
    const struct tq_host *q=&g->query;
    const struct native_host *h=s->host;
    uint64_t t=s->last.now;
    if (s->phase!=SV_ACTIVE || !s->reply || t<s->reply || g->bound_ms!=20 ||
        d->rail_ms!=ACTIVE_RAIL_MS || d->ack_ms!=ACTIVE_ACK_MS || d->core_due ||
        d->core_active!=(a->reservation!=0) || (s->pending && !d->core_active)) return false;
    a->bound=r;
    if (!d->core_active) {
        if (t-s->reply<5001) return true;
        if (t-s->reply>=5500 || s->reply>UINT64_MAX-5500) return false;
        if (d->draining || d->awaiting_start || d->ack_by || h->count ||
            h->serial.used || h->serial.pending || r->used || r->drain_by ||
            r->serial_by || r->pool_by || r->line_by || r->control_by ||
            d->schedule->waiting_job || !q->received || q->issued!=q->received ||
            t<q->lower || t-q->lower>=400 || t<g->floor || t-g->floor>=400) return true;
        if (!sd_due(d,s->reply+5500) || sd_core(d,s->last.mailbox_idle)!=SD_OK ||
            !tg_step(g,(struct sv_event){.kind=SV_TICK}) || !s->last.mailbox_idle ||
            !owner_permits(r)) return false;
        a->reservation=d->rail_start;
        uint64_t now;
        if (!gu_clock_ms(&now) || now<a->reservation || now>=d->rail_by ||
            now>=d->rail_limit || d->rail_limit-now<=250 ||
            !a->prepare(rail_context(a),a->reservation,&a->baseline) || !a->baseline) return false;
    }
    if (a->reservation!=d->rail_start) return false;
    if (!s->pending) return rs_issue(g,a->baseline,true,issue,a)!=SD_ERROR;
    int rc=rs_read(g,fetch,a);
    if (rc==SD_WAIT) return true;
    uint64_t now;
    if (rc!=SD_OK || s->pending || d->core_active || !gu_clock_ms(&now) ||
        now<a->reservation || now-a->reservation>=ACTIVE_RAIL_MS) return false;
    if (now-a->reservation>a->peak_ms) a->peak_ms=now-a->reservation;
    a->completed++;
    a->reservation=0;
    a->baseline=0;
    return true;
}

bool rail_service(struct nr *r,struct rail_actor *a) {
    if (!a || a->failed) return false;
    if (r && service(r,a)) return true;
    a->failed=true;
    return false;
}
