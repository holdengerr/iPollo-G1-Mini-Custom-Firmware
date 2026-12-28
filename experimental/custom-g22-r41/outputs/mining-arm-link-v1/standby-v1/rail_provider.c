#include "rail_provider.h"
#include "sense_host.h"
#include <unistd.h>
#include <time.h>

static bool reject(struct rail_provider *p,bool confirmation,const struct g1_sense *trace,uint64_t completed,uint32_t session) {
    if (p) {
        if (!p->failed) {
            const struct core_bus *b=&p->attempt.bus;
            struct rail_fault *f=&p->fault;
            *f=(struct rail_fault){.reason=RR_BOUNDARY,.last_phase=b->phase,.step=b->step,
                .returned=b->last_return,.error=b->last_errno};
            f->issue_begin_ns=p->attempt.issue_begin_ns;
            f->issue_end_ns=p->attempt.issue_end_ns;
            f->fetch_begin_ns=p->attempt.fetch_begin_ns;
            f->fetch_end_ns=p->attempt.fetch_end_ns;
            /* Step 4 reads pre-clear DATA0. Never infer a zero from a short read. */
            f->baseline_complete=b->step>4 || (b->step==4 && b->last_return==4);
            if (f->baseline_complete) f->baseline_word=b->baseline;
            if (p->history) {
                f->prior_total=p->history->total;
                f->prior_commands=p->history->commands;
            }
            /* cb_result reads COMMAND at 17, DATA0 at 19, DATA1 at 21,
             * repeats DATA0 at 23 and checks COMMAND at 25. The raw field
             * is zero-initialized even when no full DATA0 arrived. */
            f->first_complete=b->step>19 || (b->step==19 && b->last_return==4);
            if (f->first_complete) f->first_word=b->raw;
            if (b->phase==CB_FAILED && b->step) {
                int size=(b->step==5 || b->step==8 || b->step==15)?8:4;
                if (b->last_return<0) f->reason=RR_SYSCALL;
                else if (b->last_return!=size) f->reason=RR_SHORT;
                else if (b->step==19) f->reason=b->raw?RR_RANGE:RR_ZERO_WORD;
                else if (b->step==23) f->reason=RR_REPEAT;
                else if (b->step==2 || b->step==7 || b->step==10 ||
                         b->step==12 || (b->step==14 && !p->attempt.issue_begin_ns) ||
                         b->step==17 || b->step==21 || b->step==25)
                    f->reason=RR_MAILBOX;
            }
            if (confirmation) {
                f->reason=RR_CONFIRM;
                unsigned used=trace ? trace->trace.used : 0;
                f->confirmation_words=used;
                if (used && used<=3 && completed<=0x7fffffffu-4u) {
                    const struct g1_sense_transfer *t=&trace->trace.transfer[used-1];
                    f->confirmation.present=true;
                    f->confirmation.expected=used==2 ? session : (uint32_t)completed+4u;
                    f->confirmation.reason=trace->reason;
                    f->confirmation.clock_errno=trace->trace.clock_errno;
                    f->confirmation.address=t->address;
                    f->confirmation.pointer_ns=t->pointer_ns;
                    f->confirmation.pointer_end_ns=t->pointer_end_ns;
                    f->confirmation.read_ns=t->read_ns;
                    f->confirmation.read_end_ns=t->read_end_ns;
                    f->confirmation.pointer_rc=t->pointer_rc;
                    f->confirmation.pointer_errno=t->pointer_errno;
                    f->confirmation.read_rc=t->read_rc;
                    f->confirmation.read_errno=t->read_errno;
                    f->confirmation.complete=t->pointer_rc==4 && t->read_rc==4;
                    if (f->confirmation.complete) f->confirmation.word=t->word;
                }
            }
            rail_publish(p->sink,(struct rail_report){
                .epoch=p->epoch,.generation=p->generation,.session=p->session,.fault=*f});
        }
        p->failed=true;
        if (p->actor) p->actor->failed=true;
    }
    return false;
}
static bool stop(struct rail_provider *p) {
    return reject(p,false,NULL,0,0);
}
bool rail_confirmation_failed(struct rail_provider *p,const struct g1_sense *trace,
                              uint64_t completed,uint32_t session) {
    return reject(p,true,trace,completed,session);
}
static bool current(struct rail_provider *p,uint64_t *by,unsigned transfers,bool issued) {
    if (!p || p->failed || !p->actor || p->actor->failed || p->actor->provider!=p ||
        !p->history || !p->history->bound || p->history->failed ||
        p->history->owner!=getpid() || !p->lease) return false;
    uint64_t end=*by, seq;
    struct g1_issue next=*p->history;
    if (next.total>UINT64_MAX-transfers || (issued && next.commands==UINT64_MAX) ||
        !g1_issue_read(&next,next.fd,getpid(),p->delta,&seq) ||
        next.total!=p->history->total+transfers || seq!=next.commands ||
        seq!=p->history->commands+(unsigned)issued || !p->lease(p->actor->ctx,p->fd,&end) ||
        !end || end>*by) return false;
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 || t.tv_nsec<0 ||
        t.tv_nsec>=1000000000 || (uint64_t)t.tv_sec>(UINT64_MAX-999)/1000 ||
        (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000>=end) return false;
    *p->history=next;
    *by=end;
    return true;
}
/* Count only completed, independently traced pointer/read pairs. */
bool rail_trace(struct rail_provider *p,int fd,unsigned words,uint64_t by) {
    if (!p || p->fd!=fd || (words!=14 && words!=3) ||
        !current(p,&by,2*words,false)) return stop(p);
    return true;
}
bool rail_observed(struct rail_provider *p,uint64_t seq,bool idle) {
    uint64_t by=UINT64_MAX;
    if (!current(p,&by,0,false) || seq!=p->history->commands) return stop(p);
    const struct core_bus *b=&p->attempt.bus;
    /* Independent cold idle is required. Pending may retire before fetch. */
    if (b->phase!=CB_ISSUED && (!idle || (b->phase!=CB_NEW && !b->idle_observed)))
        return stop(p);
    return true;
}
static bool prepare(void *ctx,uint64_t start,uint32_t *baseline) {
    struct rail_provider *p=ctx;
    if (!p || !baseline || !start || !p->actor || !p->actor->bound) return stop(p);
    struct tg *g=&p->actor->bound->gate;
    const struct sv *s=&g->supervisor;
    uint64_t window=s->phase==SV_POST ? 2000 : ACTIVE_RAIL_MS;
    if ((s->phase!=SV_PAIR && s->phase!=SV_POST && s->phase!=SV_ACTIVE) ||
        start>UINT64_MAX-window || s->pending || !s->last.mailbox_idle ||
        (p->attempt.bus.phase!=CB_NEW && p->attempt.bus.phase!=CB_RESULT)) return stop(p);
    uint64_t end=start+window;
    if (end>s->end) end=s->end;
    if (s->phase==SV_ACTIVE && end>rail_reply_by(&g->serial)) end=rail_reply_by(&g->serial);
    if (!current(p,&end,0,false) || s->last.bridge_seq!=p->history->commands ||
        p->history->commands==UINT64_MAX) return stop(p);
    p->attempt=(struct bridge_owner){0};
    struct bridge_owner *a=&p->attempt;
    if (!bo_prepare(a,p->fd,start,end) || a->prepare_begin_ns<p->prior_end_ns ||
        !current(p,&a->absolute_end_ms,14,false) || a->prepare_end_ns/1000000>=a->absolute_end_ms ||
        (p->last && a->bus.baseline!=p->last)) return stop(p);
    *baseline=a->bus.baseline;
    return true;
}
static bool issue(void *ctx,uint32_t command) {
    struct rail_provider *p=ctx;
    if (!p || !current(p,&p->attempt.absolute_end_ms,0,false) ||
        !bo_issue(&p->attempt,command)) return stop(p);
    ++p->delta;
    if (!current(p,&p->attempt.absolute_end_ms,1,true) ||
        p->attempt.issue_end_ns/1000000>=p->attempt.absolute_end_ms) return stop(p);
    return true;
}
static bool fetch(void *ctx,uint32_t *out) {
    struct rail_provider *p=ctx;
    uint32_t result;
    if (!p || !out || !current(p,&p->attempt.absolute_end_ms,0,false) ||
        !bo_fetch(&p->attempt,&result) || !current(p,&p->attempt.absolute_end_ms,10,false) ||
        p->attempt.fetch_end_ns/1000000>=p->attempt.absolute_end_ms) return stop(p);
    p->prior_end_ns=p->attempt.fetch_end_ns;
    p->last=*out=result;
    return true;
}
bool rail_bind(struct rail_provider *p,struct rail_actor *a,int fd,struct g1_issue *h,rail_lease lease) {
    if (!p || p->failed || p->actor || !a || a->bound || a->failed || a->provider ||
        a->prepare || a->issue || a->fetch || a->completed || a->reservation ||
        fd<=2 || !h || !h->bound || h->failed || h->fd==fd || h->owner!=getpid() ||
        h->commands<h->baseline || !lease) return false;
    p->actor=a;
    p->history=h;
    p->delta=h->commands-h->baseline;
    p->fd=fd;
    p->lease=lease;
    a->provider=p;
    a->prepare=prepare;
    a->issue=issue;
    a->fetch=fetch;
    return true;
}
