#include "power.h"

static void fail(struct power *p, enum failure why) {
    if (p->state != FAULT) p->fault = why;
    p->state = FAULT;
    p->restart = false;
}
static void enter(struct power *p, enum phase state, uint64_t now) {
    if (p->transition == UINT64_MAX) { fail(p, CLOCK); return; }
    ++p->transition;
    p->state = state;
    p->entered = now;
}
static bool advance(struct power *p, uint64_t now) {
    if (p->state == FAULT) return false;
    if (now < p->last) fail(p, CLOCK);
    else if (p->valid_until && now>=p->valid_until) fail(p, STALE);
    else if (p->deadline && now >= p->deadline) fail(p, EXPIRED);
    p->last = now;
    return p->state != FAULT;
}
static void stopping(struct power *p, uint64_t now) {
    if (now > UINT64_MAX-6000) { fail(p, CLOCK); return; }
    /* Independent hardware must trip earlier to include actual decay. */
    if (!p->deadline || now+6000<p->deadline) p->deadline=now+6000;
    enter(p, STOPPING, now);
}
void power_init(struct power *p, uint64_t epoch, uint64_t now) {
    *p = (struct power){.epoch=epoch,.last=now};
    if (!epoch) fail(p, STALE);
    else stopping(p, now);
}

bool power_request(struct power *p, uint64_t epoch, uint64_t transition,
                   enum intent op, uint64_t now, uint64_t start_by) {
    if (!advance(p,now) || epoch!=p->epoch) return false;
    /* STOP wins even if the requested phase has just changed. */
    if (op==STOP) {
        p->restart=false;
        if (p->state!=STOPPING && p->state!=RUNDOWN && p->state!=STANDBY)
            stopping(p,now);
        else if (p->state==STANDBY) enter(p,STANDBY,now);
        return p->state!=FAULT;
    }
    if (transition!=p->transition || start_by<=now) return false;
    if (op==START && p->state==STANDBY) {
        p->deadline=start_by;
        enter(p,SPINUP,now);
    } else if (op==RESTART && p->state==MINING) {
        p->restart=true;
        p->start_by=start_by;
        stopping(p,now);
    } else return false; /* Settings changes never grant a start. */
    return p->state!=FAULT;
}

struct demand power_tick(struct power *p,const struct sample *s,uint64_t now) {
    struct demand d={.close_work=true,.maximum_fans=true};
    if (!advance(p,now)) goto trip;
    if (!s || s->epoch!=p->epoch || s->transition!=p->transition ||
        s->observed<=p->observed || s->observed<=p->entered || s->observed>now || now>=s->valid_until ||
        !sample_window_valid(s->observed,s->valid_until)) {
        fail(p,STALE); goto trip;
    }
    p->observed=s->observed;
    p->valid_until=s->valid_until;
    if (!s->protected_now || !s->owner_ok || !s->cooling_ok) {
        fail(p,PROTECTION); goto trip;
    }
    /* Unknown and unhealthy both veto operation. Neither proves rails off. */
    if (!s->rail_health) { fail(p,RAIL_UNCONFIRMED); goto trip; }
    bool off=s->execution_idle && s->rail_state_safe && s->work_closed;
    if ((p->state==RUNDOWN || p->state==STANDBY || p->state==SPINUP) && !off) {
        fail(p,LOAD); goto trip;
    }
    if (p->state!=STANDBY && p->state!=SPINUP && !s->fans_all) {
        fail(p,FAN); goto trip;
    }
    switch (p->state) {
    case STOPPING:
        /* Drain and stop concurrently. Never delay stopping for a pool reply. */
        d.stop_compute=!off;
        d.settle_submissions=!s->submissions_settled;
        if (off) {
            p->deadline=0;
            enter(p,RUNDOWN,now);
        }
        break;
    case RUNDOWN:
        d.settle_submissions=!s->submissions_settled;
        if (s->rundown_complete && s->submissions_settled) {
            if (p->restart && now<p->start_by) {
                p->deadline=p->start_by;
                enter(p,SPINUP,now);
            } else enter(p,STANDBY,now);
            p->restart=false;
        }
        break;
    case STANDBY:
        if (!s->rundown_complete || !s->submissions_settled) {
            fail(p,PROTECTION); break;
        }
        d.zero_rpm=s->passive_qualified;
        d.standby_curve=!d.zero_rpm && s->standby_speed_qualified;
        d.maximum_fans=!(d.zero_rpm || d.standby_curve);
        if (!d.zero_rpm && !s->fans_all) fail(p,FAN);
        break;
    case SPINUP:
        if (!s->rundown_complete || !s->submissions_settled) fail(p,PROTECTION);
        else if (s->fans_all) enter(p,INITIALIZING,now);
        break;
    case INITIALIZING:
        d.initialize=!s->initialized;
        if (s->initialized) enter(p,CONNECTING,now);
        break;
    case CONNECTING:
        if (!s->initialized) { fail(p,PROTECTION); break; }
        d.connect_pool=!s->pool_ready;
        if (s->pool_ready) { enter(p,MINING,now); p->deadline=0; }
        break;
    case MINING:
        if (!s->initialized || !s->pool_ready) { fail(p,PROTECTION); break; }
        d.close_work=false;
        d.maximum_fans=false; /* supervised active curve */
        d.allow_work=true;
        break;
    default: fail(p,TRIP);
    }
    if (p->state!=FAULT) return d;
trip:
    return (struct demand){.close_work=true,.maximum_fans=true,.stop_compute=true,.emergency_trip=true};
}
