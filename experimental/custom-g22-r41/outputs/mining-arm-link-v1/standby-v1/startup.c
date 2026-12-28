#include "startup.h"
#ifdef G1_RESTART_PIN
#include "startup_thermal.h"
#endif
#include "rail_split.h"
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

static bool permitted(struct startup *a) {
    const struct owner *o=a->owner;
    if (!o || o->pid!=getpid() || !o->reviewed || !o->bound || o->reactor ||
        !o->clock_ms || !a->transition || o->delivered!=a->transition) return false;
    const struct power *p=&o->power;
    uint64_t now=o->clock_ms(o->context);
    return p->epoch==a->epoch && p->transition==a->transition &&
        p->state==INITIALIZING && !p->fault && p->observed>p->entered &&
        now>=p->last && now<p->valid_until && now<p->deadline;
}
static bool send_core(void *ctx,uint32_t word) {
    struct startup *a=ctx;
    return permitted(a) && a->rail->issue(rail_context(a->rail),word);
}
static bool read_core(void *ctx,uint32_t *word) {
    struct startup *a=ctx;
    return permitted(a) && a->rail->fetch(rail_context(a->rail),word);
}

static bool sample_core(struct startup *a) {
    struct tg *g=&a->reactor->gate;
    struct sv *s=&g->supervisor;
    struct rail_actor *b=a->rail;
    bool pair=s->phase==SV_PAIR;
    uint64_t t=s->last.now,now;
    if (!gu_clock_ms(&now) || now<t || (a->prepared_at &&
        (now<a->prepared_at || now-a->prepared_at>=(pair?ACTIVE_RAIL_MS:2000)))) return false;
    if (s->pending) {
        if (!a->prepared_at) return false;
        if (!pair && (s->last.tach<=s->arm || !g->selected)) return true;
        int rc=rs_read(g,read_core,a);
        if (rc==SD_WAIT) return true;
        if (rc!=SD_OK || !gu_clock_ms(&now) || now<a->prepared_at ||
            now-a->prepared_at>=(pair?ACTIVE_RAIL_MS:2000)) return false;
        if (pair && ++a->pair>2) return false;
        a->prepared_at=0;
        b->baseline=0;
        return true;
    }
    if (pair) {
        if (s->reply && (t<s->reply || t-s->reply<5001)) return t>=s->reply;
    } else {
        if (!s->arm || t<s->arm || a->pair!=2) return false;
        if (t-s->arm<=g->bound_ms) return true;
    }
    if (!a->prepared_at) {
        if (!s->last.mailbox_idle || !permitted(a) || !gu_clock_ms(&a->prepared_at) ||
            !a->prepared_at || !b->prepare(rail_context(b),a->prepared_at,&b->baseline) ||
            (s->reply && !b->baseline)) return false;
    }
    if (!gu_clock_ms(&now) || now<a->prepared_at ||
        now-a->prepared_at+250>=(pair?ACTIVE_RAIL_MS:2000)) return false;
    return rs_issue(g,b->baseline,true,send_core,a)!=SD_ERROR;
}

static bool receive_frame(struct startup *a,size_t size) {
    struct tg *g=&a->reactor->gate;
    size_t used=g->supervisor.host->serial.used;
    struct pollfd fd={.fd=a->uart->fd,.events=POLLIN};
    int rc=poll(&fd,1,0);
    if (!rc) return true;
    unsigned char data[24];
    if (rc!=1 || fd.revents!=POLLIN || used>=size || size>sizeof data) return false;
    ssize_t n=read(fd.fd,data,size-used);
    if (n<=0) return false;
    const struct receiver *rx=&g->supervisor.host->serial;
    uint32_t previous=rx->thermal_seq;
    if (!tg_step(g,(struct sv_event){.kind=SV_RX,.bytes=data,.n=(size_t)n})) return false;
    /* A partial frame does not advance the sequence. The first complete
     * frame may establish continuity without qualifying as a replacement. */
    if (size==24 && rx->thermal_seq!=previous) {
        if (!a->first_report_ms) a->first_report_ms=rx->thermal_arrival;
        if (g->selected && g->selected==rx->thermal_seq && !a->selected_report_ms)
            a->selected_report_ms=rx->thermal_arrival;
    }
    return true;
}
static bool same_publication(struct startup *a) {
    uint64_t epoch,at;
    return a->tach(a->rail->ctx,&epoch,&at) && epoch==a->tach_epoch && at==a->publication;
}
static bool step(struct startup *a) {
    struct tg *g=&a->reactor->gate;
    struct sv *s=&g->supervisor;
    uint64_t now;
    if (!permitted(a) || a->uart->reactor || !gu_current(a->uart) || g->bound_ms!=20 || g->attached ||
        !tg_step(g,(struct sv_event){.kind=SV_TICK})) return false;
    if (s->phase==SV_PAIR && !s->first && !a->prepared_at) {
        /* Two settles, inter-read pause, minimum ARM phase and post settle.
         * Necessary lower bound only. Never increase either deadline. */
        const struct power *p=&a->owner->power;
        uint64_t boot=a->owner->clock_ms(a->owner->context);
        if (boot>=p->deadline || p->deadline-boot<=6172 ||
            s->end<=s->last.now || s->end-s->last.now<=6172) return false;
    }
    switch (s->phase) {
    case SV_PAIR: return sample_core(a);
    case SV_READY: {
        static const uint8_t tx[]={255,85,2,0,164,164,201,188};
        if (a->pair!=2 || a->sent || !a->tach(a->rail->ctx,&a->tach_epoch,&a->publication)
            || !a->tach_epoch || !a->publication) return false;
        if (a->publication<=s->second || a->publication>s->last.now ||
            s->last.now-a->publication>50) return true;
#ifdef G1_RESTART_PIN
        /* Stay in READY so the foreground can still refresh the RAM sample. */
        if (!startup_thermal_reachable(a->publication,s->last.thermal,g->bound_ms)) {
            if (a->deferred_turns<UINT32_MAX) ++a->deferred_turns;
            return true;
        }
#endif
        int bytes;
        if (gu_idle(a->uart,&now)!=1 || ioctl(a->uart->fd,FIONREAD,&bytes) || bytes ||
            !tg_step(g,(struct sv_event){.kind=SV_A4_TX,.bytes=tx,.n=sizeof tx}) ||
            !same_publication(a) || !permitted(a) || !gu_clock_ms(&now) ||
            now<a->publication || now-a->publication>50) return false;
        a->tx_floor_ms=s->last.thermal; /* write attempt, check sent separately */
        return write(a->uart->fd,tx,sizeof tx)==sizeof tx && gu_clock_ms(&a->sent) &&
            a->sent>=now && a->sent-a->publication<=50;
    }
    case SV_A4:
        if (!a->sent || !receive_frame(a,8) || !same_publication(a) ||
            !gu_clock_ms(&now) || now<a->sent || now-a->publication>800) return false;
        if (s->phase==SV_INIT) a->next_witness=now+2;
        return true;
    case SV_INIT: {
        uint32_t word;
        if (!a->sent || !same_publication(a) || !gu_clock_ms(&now) || now<a->sent ||
            now-a->publication>800 || !a->next_witness) return false;
        if (now<a->next_witness) return true;
        if (!permitted(a) || !a->witness(a->rail->ctx,&word) ||
            !tg_step(g,(struct sv_event){.kind=SV_WITNESS,.word=word})) return false;
        if (s->arm && !a->arm_ms) a->arm_ms=s->arm;
        if (!same_publication(a) || s->last.now-a->publication>800) return false;
        a->next_witness=s->last.now+2;
        return !s->arm || (s->arm>=a->publication && s->arm-a->publication>=400);
    }
    case SV_POST: return receive_frame(a,24) && sample_core(a);
    default: return false;
    }
}
int startup_turn(struct startup *a) {
    if (!a || a->failed || a->ready) return -1;
    struct rail_actor *b=a->rail;
    if (!b || b->failed || !a->uart || !a->reactor || !a->tach || !a->witness ||
        !b->prepare || !b->issue || !b->fetch || (b->bound && b->bound!=a->reactor)) goto fail;
    b->bound=a->reactor;
    if (!step(a) || !permitted(a)) goto fail;
    if (a->reactor->gate.supervisor.phase!=SV_ACTIVE) return 0;
    if (a->pair!=2 || !a->sent || a->prepared_at || !tg_ready(&a->reactor->gate)) goto fail;
    a->ready=true;
    return 1;
fail:
    a->failed=true;
    if (b) b->failed=true;
    return -1;
}

static bool handoff(const struct startup *a) {
    const struct owner *o=a->owner;
    if (!o || !o->clock_ms || o->pid!=getpid() || o->reactor || !o->reviewed || !o->bound ||
        a->transition==UINT64_MAX || o->delivered!=a->transition+1) return false;
    const struct power *p=&o->power;
    uint64_t now=o->clock_ms(o->context);
    return p->epoch==a->epoch && p->state==CONNECTING && p->transition==o->delivered &&
        p->observed>p->entered && !p->fault && now>=p->last &&
        now<p->deadline && now<p->valid_until;
}
bool startup_wait(struct startup *a) {
    if (!a || a->failed || !a->ready || !handoff(a) || !a->rail || a->rail->failed ||
        !a->reactor || a->rail->bound!=a->reactor || !a->uart ||
        a->uart->reactor || !gu_current(a->uart) || a->reactor->gate.attached ||
        !tg_step(&a->reactor->gate,(struct sv_event){.kind=SV_TICK}) ||
        !receive_frame(a,24) || !tg_ready(&a->reactor->gate) || !handoff(a)) {
        if (a) a->failed=true;
        return false;
    }
    return true;
}
