#define _GNU_SOURCE
#include <sys/mman.h>
#include "parent_health.h"
#include "rail_export.h"
#include "sd_initial.h"
#include <string.h>
#include <time.h>
#include "awake.h"
#include <unistd.h>
#include "../commission-direct-tach-v1/active_tach.h"

_Static_assert(__atomic_always_lock_free(8,0),"shared heartbeat needs atomic 64-bit access");
enum { MS=1000000, HEARTBEAT=20000000, EVIDENCE_MS=1000 };
static uint64_t clock_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-2000000000)/1000000000) return 0;
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
bool pulse_publish(const struct pulse_writer *w) {
    if (!w || !w->slot || w->worker!=getpid()) return false;
    uint64_t t=clock_ns();
    uint64_t old=atomic_load(&w->slot->at);
    if (!t || t<old || (old && t-old>=HEARTBEAT)) return false;
    atomic_store(&w->slot->at,t);
    return true;
}
static uint64_t min_ns(uint64_t a,uint64_t b) { return a<b?a:b; }
enum g1_tach_result parent_tach_step(struct parent_health *p) {
    if (!p || p->failed) return GT_STOP;
    p->failed=true;
    struct g1_tach *t=&p->tach;
    uint64_t now=awake_sample(&p->awake)/MS;
    if (!now || !p->boot || t->boot!=p->boot || !t->birth || t->pid<=1 ||
        t->failed || now<t->checked) return GT_STOP;
    if (!p->prime_until) {
        if (t->checked || t->epoch || t->floor || p->scan.first.epoch) return GT_STOP;
        p->prime_until=now+G1_ACTIVE_TACH_MS;
    }
    bool priming=!p->scan.first.epoch;
    if (priming && now>=p->prime_until) return GT_STOP;
    if (!t->checked || now-t->checked>=5) {
        enum g1_tach_result r=g1_tach_poll(t);
        if (r!=(t->floor?GT_READY:GT_PRIMING)) return GT_STOP;
        now=awake_sample(&p->awake)/MS;
    }
    if (!t->checked || now<t->checked || now-t->checked>=5 ||
        (priming && now>=p->prime_until)) return GT_STOP;
    if (t->floor) {
        if (!g1_recent_tach(now,t->floor) || !scan_accept(&p->scan,t)) return GT_STOP;
    } else if (!priming) return GT_STOP;
    p->failed=false;
    return t->floor?GT_READY:GT_PRIMING;
}

uint64_t parent_health_observe(void *ctx,pid_t pid,const struct uart_admission *a,
                               enum bridge_stage stage,int bus,int uart,uint64_t *sampled) {
    struct parent_health *p=ctx;
    if (!p || p->failed) return 0;
    p->failed=true;
    p->rejection=PH_INPUT;
    if (!a || !sampled || !p->read || !p->pulse || !p->boot || !p->owner ||
        !p->reference || !a->epoch || a->epoch!=p->epoch || pid<=1 || pid!=p->worker ||
        !a->session || !a->generation || !p->tach.checked || !p->tach.floor) return 0;
    p->failed=false;
    p->rejection=PH_TACH;
    if (parent_tach_step(p)!=GT_READY) { p->failed=true; return 0; }
    p->failed=true;
    struct tg_sample x={0};
    uint64_t cap=p->read(p->cooling_fd?p->cooling_ctx:p->board,a,stage,bus,uart,&x);
    struct sv_frame *f=&x.frame,*l=&p->last;
    uint64_t progress=atomic_load(&p->pulse->at),now=awake_sample(&p->awake);
    if (!now) { p->rejection=PH_CLOCK; return 0; }
    p->rejection=PH_PULSE;
    if (!progress || progress<p->progress || progress>now || now-progress>=HEARTBEAT) return 0;
    p->rejection=PH_BOARD;
    if (p->tach.floor>p->tach.checked || !cap || cap<=now || x.bound_ms!=20 || x.session!=a->session || x.reference!=p->reference ||
        f->boot!=p->boot || f->owner!=p->owner || !f->now || f->now>now/MS) return 0;
    if (now-f->now*MS>2*MS) {
        p->rejection=PH_AGE;
        p->rejected_age_ns=now-f->now*MS;
        return 0;
    }
    /* Distinguish stale inputs from a stale envelope. Compare with the
     * actual observation instant, including time spent reading the board.
     * A missing or future timestamp remains a malformed frame. */
    p->rejection=PH_FRAME;
    if (!f->thermal || f->thermal>f->now || !f->watchdog || f->watchdog>f->now) return 0;
    uint64_t thermal_age=now-f->thermal*MS, watchdog_age=now-f->watchdog*MS;
    if (thermal_age>=EVIDENCE_MS*MS || watchdog_age>=EVIDENCE_MS*MS) {
        bool thermal=thermal_age>=EVIDENCE_MS*MS;
        p->rejection=thermal?PH_THERMAL_AGE:PH_WATCHDOG_AGE;
        p->rejected_age_ns=thermal?thermal_age:watchdog_age;
        return 0;
    }
    if (!g1_tach_frame(&p->tach,f) ||
        (f->flags&SV_GUARDS)!=SV_GUARDS || !g1_recent_tach(f->now,f->tach) ||
        f->hold || !f->sensor1 || f->sensor1>=0x1951 ||
        f->free_kib<9500u ||
        (stage!=OWNED && !f->mailbox_idle)) return 0;
    for (unsigned i=0;i<4;i++)
        if (((f->sensor1>>(4*i))&15)>9 || f->rpm[i]<4000 || f->rpm[i]>12500) return 0;
    p->rejection=PH_SEQUENCE;
    /* A completed command may leave an idle mailbox. Only an interval
     * touching worker ownership may contain a new command. */
    if ((unsigned)stage>DROPPED || (l->now && p->last_stage!=OWNED &&
        stage!=OWNED && f->bridge_seq!=l->bridge_seq)) return 0;
    if (l->now && (f->now<l->now || f->thermal<l->thermal || f->tach<l->tach ||
        f->watchdog<l->watchdog || f->bridge_seq<l->bridge_seq ||
        (f->thermal==l->thermal && f->sensor1!=l->sensor1) ||
        (f->tach==l->tach && memcmp(f->rpm,l->rpm,sizeof f->rpm)))) return 0;
    cap=min_ns(cap,progress+HEARTBEAT);
    /* Acquisition times are rounded down. Never add a rounding tick to a lease. */
    cap=min_ns(cap,(f->thermal+EVIDENCE_MS)*MS);
    cap=min_ns(cap,(f->watchdog+EVIDENCE_MS)*MS);
    cap=min_ns(cap,(f->tach+G1_ACTIVE_TACH_MS)*MS);
    cap=min_ns(cap,(p->tach.checked+1001)*MS);
    if (cap<=now) { p->rejection=PH_EXPIRY; return 0; }
    p->rejection=PH_OK;
    tach_rate_update(&p->observed,&p->tach);
    *sampled=f->now*MS;
    p->report_until_ns=cap;
    p->progress=progress;
    p->last_stage=stage;
    p->last=*f;
    p->failed=false;
    return cap;
}


bool worker_link_prepare(struct worker_link *l) {
    if (!l || l->parent || l->bound || l->slot || getpid()<=1) return false;
    l->parent=getpid();
    struct worker_pulse *slot=mmap(NULL,sizeof *slot,PROT_READ|PROT_WRITE,
                                   MAP_SHARED|MAP_ANONYMOUS,-1,0);
    if (slot==MAP_FAILED) return false;
    if (!uart_guard_pair(l->fd)) { munmap(slot,sizeof *slot); return false; }
    if (l->fd[0]<3 || l->fd[1]<3) {
        close(l->fd[0]); close(l->fd[1]); munmap(slot,sizeof *slot);
        return false;
    }
    atomic_init(&slot->at,0);
    atomic_init(&slot->diagnostic.committed,0);
    l->slot=slot;
    return true;
}
/* Historical TGID does not carry a birth time. Even accidental reuse
 * must stop before the child can claim a grant or publish a pulse. */
static bool history_pair(const struct worker_link *l,pid_t child) {
    const struct g1_issue *h=l->sd_history;
    if (!h) return !l->parent_cooling_fd;
    return l->parent_cooling_fd>2 && h->bound && !h->failed &&
        (h->total ? h->owner>0 : sd_empty_history(h)) && h->owner!=child && h->fd>2 &&
        h->fd!=l->parent_capture_fd && h->fd!=l->parent_cooling_fd &&
        h->fd!=l->fd[0] && h->fd!=l->fd[1];
}
bool worker_link_history(const struct worker_link *l,const struct g1_issue **dst) {
    if (!l || !dst || !l->bound || l->writer.worker!=getpid() ||
        l->parent!=getppid() || l->fd[0]!=-1) return false;
    if (!l->sd_history) return true; /* Non-SD providers keep their own path. */
    if ((*dst && *dst!=l->sd_history) || l->sd_history->owner==getpid()) return false;
    *dst=l->sd_history;
    return true;
}
bool worker_link_child(struct worker_link *l,struct uart_guard *g,const struct pulse_writer **device) {
    if (!l || l->bound || !l->slot || !g || g->pulse || g->peer || g->failed ||
        !device || *device || !history_pair(l,getpid()) || getppid()!=l->parent || atomic_load(&l->slot->at)) return false;
    l->bound=true;
    /* Direct fork, no exec to honor FD_CLOEXEC. Drop before publishing writer. */
    if (l->parent_cooling_fd) {
        int fd=l->parent_cooling_fd;
        if (fd<3 || fd==l->parent_capture_fd || fd==l->fd[0] ||
            fd==l->fd[1] || close(fd)) return false;
        l->parent_cooling_fd=0;
    }
    if (l->parent_capture_fd) {
        if (l->parent_capture_fd<3 || l->parent_capture_fd==l->fd[0] ||
            l->parent_capture_fd==l->fd[1] || close(l->parent_capture_fd)) return false;
        l->parent_capture_fd=0;
    }
    if (close(l->fd[0])) return false;
    l->fd[0]=-1;
    l->writer=(struct pulse_writer){l->slot,getpid()};
    *device=g->pulse=&l->writer;
    return true;
}
bool worker_link_release(struct worker_link *l,struct parent_health *p,pid_t reaped,
                         const struct uart_admission *a) {
    if (!l || !p || !a || !l->bound || !l->slot || getpid()!=l->parent ||
        reaped<=1 || reaped!=p->worker || p->pulse!=l->slot) return false;
    l->archived=rail_collect(&l->slot->diagnostic,p->epoch==a->epoch?a->epoch:0,
                             a->generation,a->session);
    if (munmap(l->slot,sizeof *l->slot)) return false;
    p->pulse=NULL;
    l->slot=NULL;
    return true;
}
bool worker_link_export(const struct worker_link *l,int dir) {
    return l && l->bound && !l->slot && l->parent==getpid() &&
           rail_export(dir,&l->archived);
}
bool worker_link_parent(struct worker_link *l,pid_t child,struct parent_health *p) {
    if (!l || l->bound || !l->slot || getpid()!=l->parent || child<=1 || child==l->parent ||
        !p || p->failed || !history_pair(l,child) || p->cooling_fd!=l->parent_cooling_fd || p->worker || p->pulse || !p->read || !p->boot || !p->owner ||
        !p->epoch || !p->reference || p->tach.boot!=p->boot || !p->tach.birth ||
        !p->tach.pid || !p->tach.floor || !p->tach.checked || p->tach.failed) return false;
    l->bound=true;
    if (close(l->fd[1])) return false;
    l->fd[1]=-1;
    p->worker=child;
    p->pulse=l->slot;
    return true;
}

bool worker_link_run(struct worker_link *l,struct uart_parent *p,struct parent_health *h,
                     struct parent_watch w,uint64_t lease,uint64_t end) {
    if (!p) return false;
    if (!l || !h || !l->bound || !l->slot || l->parent!=getpid() ||
        l->fd[0]!=p->guard.channel || l->fd[1]!=-1 || h->worker!=p->guard.peer ||
        h->pulse!=l->slot || h->failed || h->progress || p->ctx!=h || p->lease ||
        w.observe!=parent_health_observe || !w.trip || !w.protect) goto fail;
    for (;;) {
        uint64_t now=clock_ns();
        if (!now || now>=lease || lease-now>HEARTBEAT || now>=end ||
            now>=p->guard.admission.until_ns) goto fail;
        if (atomic_load(&l->slot->at)) return uart_parent_run(p,w,lease,end);
        uint64_t cap=min_ns(lease,min_ns(end,p->guard.admission.until_ns));
        struct timespec pause={0,(long)min_ns(cap-now,100000)};
        if (nanosleep(&pause,NULL)) goto fail;
    }
fail:
    return uart_parent_run(p,w,0,end);
}
