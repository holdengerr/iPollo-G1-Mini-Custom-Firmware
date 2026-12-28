#include "runtime.h"

/* Boot-time ownership deadlines and monotonic transport time are separate. */
static bool connecting(const struct owner *o,uint64_t epoch,uint64_t transition) {
    if (!o || !o->reviewed || !o->bound || !o->clock_ms || !transition ||
        o->power.state!=CONNECTING || o->power.epoch!=epoch ||
        o->power.transition!=transition || o->delivered!=transition ||
        o->power.observed<=o->power.entered || o->power.fault) return false;
    uint64_t now=o->clock_ms(o->context);
    return now>=o->power.last && now<o->power.valid_until && now<o->power.deadline;
}

enum progress runtime_attach(struct startup *a,struct scheduler *s,
                             struct connection *c,int *pool,struct nr_ops limits) {
    uint64_t now;
    if (!c || !c->running) return FAILED_LOGIN;
    struct owner *o=a?a->owner:NULL;
    struct nr *r=a?a->reactor:NULL;
    struct gu_uart *u=a?a->uart:NULL;
    if (!connecting(o,c->epoch,c->transition) || o->reactor || !r || !u || !s ||
        a->epoch!=c->epoch || a->transition==UINT64_MAX || a->transition+1!=c->transition ||
        c->by>r->gate.supervisor.end || atomic_load(&c->canceled) ||
        limits.rail_ms!=ACTIVE_RAIL_MS || limits.ack_ms!=ACTIVE_ACK_MS ||
        !limits.login_ms || !startup_wait(a) || !connecting(o,c->epoch,c->transition)) {
        connection_cancel(c);
        return FAILED_REAP_PENDING;
    }
    enum progress result=connection_collect(c,o?o->power.epoch:0,
                                             o?o->power.transition:0,pool);
    if (result!=CONNECTED) return result;
    if (!gu_current(u) || !gu_clock_ms(&now) || now>=c->by || c->by-now>500)
        return FAILED_LOGIN;
    if (limits.login_ms>c->by-now) limits.login_ms=(uint32_t)(c->by-now);
    if (s->host || !sc_init(s,r->gate.supervisor.host,30000,12000) ||
        !sc_begin(s,1) || !connecting(o,c->epoch,c->transition) ||
        !gu_attach(u,r,s,*pool,limits)) return FAILED_LOGIN;
#ifdef G1_RESTART_PIN
    if (!a->bridge) return FAILED_LOGIN;
    r->output_bridge=a->bridge;
#endif
    if (r->control_by>c->by) r->control_by=c->by;
    if (!gu_clock_ms(&now) || now>=c->by || !connecting(o,c->epoch,c->transition) ||
        !owner_link(o,r,c->epoch,c->transition)) return FAILED_LOGIN;
    return CONNECTED;
}

/* -1 terminal, 0 waiting, 1 login acknowledged and template requested. */
int runtime_login(struct nr *r,uint64_t cutoff) {
    uint64_t now;
    if (!r || !r->controller || r->controller->reactor!=r ||
        !connecting(r->controller,r->owner_epoch,r->connecting) ||
        r->pool!=r->linked_pool || !gu_clock_ms(&now) || now>=cutoff ||
        !nr_once(r,0) || r->fault || !gu_clock_ms(&now) || now>=cutoff ||
        !connecting(r->controller,r->owner_epoch,r->connecting) ||
        r->stats.jobs || r->stats.submits) return -1;
    const struct scheduler *s=r->gate.serial.schedule;
    return s->authenticated && !r->template_due && s->template_pending;
}

bool runtime_work(struct owner *o,struct nr *r,struct demand d,struct rail_actor *rail) {
    if (!rail || rail->failed || !rail->prepare || !rail->issue || !rail->fetch ||
        (rail->bound && rail->bound!=r) || !o || !r || o->reactor!=r || !d.allow_work || d.close_work ||
        d.emergency_trip || d.stop_compute || !owner_permits(r)) return false;
    /* owner_work_ready may revoke. Never access r after a failed check. */
    if (!owner_work_ready(o,r->owner_epoch,r->connecting)) return false;
    if (!r->query_at && r->gate.supervisor.host->serial.last_started) {
        uint64_t now=r->gate.supervisor.last.now;
        if (now==UINT64_MAX) return false;
        r->query_at=now+1;
    }
    return nr_once(r,0) && rail_service(r,rail) && owner_permits(r);
}
