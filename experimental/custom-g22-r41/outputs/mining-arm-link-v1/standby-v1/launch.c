#include "owner.h"
#include "boot_bridge.h"
#include "reactor.h"
#include <unistd.h>
#include <time.h>

/* Non-reentrant check after owner_work_ready. No filesystem operations or
 * user callbacks here. Errors return through nr_once before revocation. */
bool owner_permits(const struct nr *r) {
    const struct owner *o=r?r->controller:NULL;
    if (!o || o->reactor!=r || !o->bound || o->pid!=getpid() || o->file<0 ||
        o->dir<0 || r->fault || !r->gate.attached || r->stats.reconnects ||
        r->pool!=r->linked_pool || !r->gate.supervisor.host ||
        r->gate.supervisor.host->serial.session!=o->mcu_session) return false;
    const struct power *p=&o->power;
    if (p->state!=MINING || p->fault || p->epoch!=r->owner_epoch ||
        o->delivered!=r->connecting || p->transition!=r->connecting+1 ||
        p->observed<=p->entered) return false;
    struct timespec ts;
    if (clock_gettime(CLOCK_BOOTTIME,&ts)) return false;
    uint64_t now=(uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
    return now>=p->last && now<p->valid_until;
}

/* The final tg_step already queried the continuity source. No callbacks
 * after the readiness poll. Recheck its exclusive monotonic lease here. */
bool owner_output_current(const struct nr *r) {
    const struct boot_bridge *b=r->output_bridge;
    if (!b) return true; /* unbound legacy reactor */
    const struct owner *o=r->controller;
    if (!o || !b->tx || b->failed || !b->claimed || !b->active || !b->ready ||
        o->transfer!=b->tx || b->tx->owner!=o || b->tx->phase!=TX_VERIFIED ||
        o->mcu_session!=b->session || b->tx->epoch!=o->power.epoch) return false;
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts) || ts.tv_sec<0 || ts.tv_nsec<0 ||
        ts.tv_nsec>=1000000000 || (uint64_t)ts.tv_sec>(UINT64_MAX-ts.tv_nsec)/1000000000u)
        return false;
    uint64_t ns=(uint64_t)ts.tv_sec*1000000000u+ts.tv_nsec;
    return ns>=b->receipt.last_ns && ns<b->ceiling && ns<b->trial_end;
}

/* Single event loop, called after successful reactor service only. Bind the
 * reactor before its first issue. Stop destroys the borrowed association. */
bool owner_link(struct owner *o,struct nr *r,uint64_t epoch,uint64_t connecting) {
    if (!o || !r || r->controller || r->stats.reconnects || o->reactor || o->power.state!=CONNECTING ||
        o->power.epoch!=epoch || o->power.transition!=connecting ||
        !connecting || o->delivered!=connecting || !r->gate.attached || r->fault) return false;
    const struct native_host *h=r->gate.serial.transport.host;
    if (!h || h->failed || !h->serial.session || h->serial.failed ||
        (o->highest_session && h->serial.session!=o->highest_session) ||
        h->serial.issued || h->serial.last_started || r->stats.jobs) return false;
    r->controller=o;
    r->owner_epoch=epoch;
    r->connecting=connecting;
    r->linked_pool=r->pool;
    o->reactor=r;
    o->mcu_session=h->serial.session;
    return true;
}

bool owner_started(struct owner *o,const struct nr *r,uint64_t epoch,uint64_t connecting) {
    if (!o || !r || r!=o->reactor || !owner_work_ready(o,epoch,connecting)) return false;
    const struct dispatch *d=&r->gate.serial;
    const struct native_host *h=d->transport.host;
    if (!h || h->failed || !r->gate.attached || r->fault || !r->stats.jobs ||
        !r->frame || r->drain_by || d->draining || d->awaiting_start ||
        r->stats.drained_ms<r->stats.last_write_ms) return false;
    const struct receiver *rx=&h->serial;
    if (rx->session!=o->mcu_session || rx->failed || rx->pending ||
        !rx->issued || rx->issued!=rx->last_started || rx->issued!=h->host.link.started ||
        rx->issued!=h->host.link.issued || rx->issued<=o->last_started_job) return false;
    o->last_started_job=rx->issued;
    return true;
}
