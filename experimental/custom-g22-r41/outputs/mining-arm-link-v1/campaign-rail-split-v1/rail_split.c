#define _POSIX_C_SOURCE 200809L
#include "rail_split.h"
#include <time.h>

#define NS_PER_MS UINT64_C(1000000)
static bool stamp(uint64_t *ns)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-999999999)/1000000000) return false;
    *ns=(uint64_t)t.tv_sec*1000000000+(uint32_t)t.tv_nsec;
    return true;
}

static int stop(struct tg *g)
{
    if (g && g->supervisor.phase>SV_EMPTY && g->supervisor.phase<SV_HOLD) {
        struct sv *s=&g->supervisor;
        struct sv_frame f=s->last;
        uint64_t ns;
        if (stamp(&ns) && ns/NS_PER_MS>f.now) f.now=ns/NS_PER_MS;
        if (f.now<s->stop_floor) f.now=s->stop_floor;
        (void)sv_step(s,&f,(struct sv_event){.kind=SV_STOP});
    }
    return SD_ERROR;
}

static bool before_io(struct tg *g,uint64_t *ns)
{
    if (!g || !tg_step(g,(struct sv_event){.kind=SV_TICK}) || !stamp(ns)) return false;
    const struct sv *s=&g->supervisor;
    const struct dispatch *d=&g->serial;
    uint64_t now=*ns/NS_PER_MS;
    if (now<s->last.now || now>=s->end ||
        (s->pending && now-s->request>=2000)) return false;
    if (s->phase==SV_ACTIVE)
        return g->attached && d->core_active && now<d->rail_limit &&
            (!d->ack_by || now<d->ack_by) && (s->pending || now<d->rail_by);
    return !g->attached && (s->phase==SV_PAIR || s->phase==SV_POST);
}

int rs_issue(struct tg *g,uint32_t baseline,bool cleared,
             bool (*issue)(void *,uint32_t),void *ctx)
{
    struct sv_event e={.kind=SV_REQUEST,.word=0xc0018b02u,
                       .baseline=baseline,.clear_verified=cleared};
    if (!issue || !cleared || !before_io(g,&e.io_begin_ns)) return stop(g);
    const struct sv *s=&g->supervisor;
    uint64_t now=e.io_begin_ns/NS_PER_MS;
    e.reservation=s->phase==SV_ACTIVE ? g->serial.rail_start : s->last.now;
    /* No new physical write when the earliest legal DATA0 read is
     * already outside the reserved window. Completion may still overrun. */
    if (s->end-now<=250 ||
        (s->phase==SV_ACTIVE && g->serial.rail_limit-now<=250) ||
        (s->phase==SV_PAIR && now-s->start>=9750)) return stop(g);
    if (s->pending || !s->last.mailbox_idle || s->last.bridge_seq==UINT64_MAX ||
        (s->reply && !baseline) || e.reservation>now ||
        (s->phase==SV_POST && (e.reservation<=s->arm || now-s->arm>1000)) ||
        (s->phase==SV_PAIR && now-s->start>=10000) ||
        (s->phase!=SV_POST && !s->reply && now-s->start>1000)) return stop(g);
    if (s->phase!=SV_POST && s->reply) {
        if (now-s->reply>6000 || e.reservation<s->reply ||
            e.io_begin_ns<s->reply_done_ns) return stop(g);
        if (e.reservation-s->reply<5000)
            return s->phase==SV_ACTIVE ? stop(g) : SD_WAIT;
        if (e.io_begin_ns-s->reply_done_ns<5000*NS_PER_MS) return SD_WAIT;
    }
    if (!issue(ctx,e.word) || !stamp(&e.io_end_ns) || !tg_step(g,e)) return stop(g);
    uint64_t completed=e.io_end_ns/NS_PER_MS;
    if (s->end-completed<=250 ||
        (s->phase==SV_ACTIVE && g->serial.rail_limit-completed<=250) ||
        (s->phase==SV_PAIR && completed-s->start>=9750)) return stop(g);
    return SD_OK;
}

int rs_read(struct tg *g,bool (*read_data)(void *,uint32_t *),void *ctx)
{
    struct sv_event e={.kind=SV_REPLY};
    if (!read_data || !before_io(g,&e.io_begin_ns)) return stop(g);
    const struct sv *s=&g->supervisor;
    if (!s->pending || !s->issued_ns || e.io_begin_ns<s->issued_ns) return stop(g);
    if (e.io_begin_ns-s->issued_ns<250*NS_PER_MS) return SD_WAIT;
    if (!read_data(ctx,&e.word) || !stamp(&e.io_end_ns) || !tg_step(g,e)) return stop(g);
    return SD_OK;
}
