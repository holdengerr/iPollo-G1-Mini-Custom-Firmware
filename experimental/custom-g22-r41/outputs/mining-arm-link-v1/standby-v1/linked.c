#define _GNU_SOURCE
#include "linked.h"
#include <errno.h>
#include <sys/socket.h>
#include <time.h>

static bool before_limit(uint64_t limit) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        t.tv_nsec<0 || t.tv_nsec>=1000000000 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-t.tv_nsec)/1000000000) return false;
    uint64_t now=(uint64_t)t.tv_sec*1000000000+t.tv_nsec;
    return now && now<limit;
}

static enum link_result packet_step(int fd,bool tx,uint64_t limit,void *data,size_t size) {
    if (!before_limit(limit)) return LINK_FAIL;
    ssize_t n=tx ? send(fd,data,size,MSG_NOSIGNAL|MSG_DONTWAIT) :
                   recv(fd,data,size,MSG_TRUNC|MSG_DONTWAIT);
    int err=errno;
    if (!before_limit(limit)) return LINK_FAIL;
    if (n<0 && (err==EAGAIN || err==EWOULDBLOCK)) return LINK_WAIT;
    return n==(ssize_t)size ? LINK_DONE : LINK_FAIL;
}

enum link_result linked_ready(int fd,bool tx,uint64_t limit) {
    char c='R';
    enum link_result r=packet_step(fd,tx,limit,&c,1);
    return r==LINK_DONE && c!='R' ? LINK_FAIL : r;
}

static bool valid_offer(const uint64_t w[4]) {
    return w[0] && w[1] && before_limit(w[2]) && w[3] &&
           w[3]!=8421221u && w[3]<=UINT32_MAX;
}

enum link_result linked_offer(int fd,bool tx,uint64_t limit,struct uart_admission *a) {
    if (!a) return LINK_FAIL;
    uint64_t w[4]={0};
    if (tx) {
        w[0]=a->epoch; w[1]=a->generation; w[2]=a->until_ns; w[3]=a->session;
        if (!valid_offer(w)) return LINK_FAIL;
        if (limit>w[2]) limit=w[2];
    }
    enum link_result r=packet_step(fd,tx,limit,w,sizeof w);
    if (r!=LINK_DONE) return r;
    if (!valid_offer(w)) return LINK_FAIL;
    if (!tx) *a=(struct uart_admission){w[0],w[1],w[2],(uint32_t)w[3]};
    return LINK_DONE;
}

#include <unistd.h>

bool linked_select_capture(struct linked_parent *b,struct debug_child *d,
                           enum capture_kind mode,const char *exe,const char *boot,
                           const char *stage,int log_dir,unsigned window,uint64_t arm_by) {
    if (!b || !d || b->capture || b->pinned_capture || b->parent.guard.peer ||
        b->parent.guard.failed || b->health.failed || d->owner) return false;
    b->capture=d;
    switch (mode) {
    case CAPTURE_JOURNAL:
        return log_dir==-1 && stage && stage[0]=='/' &&
               debug_spawn(d,exe,stage,boot,window,arm_by);
    case CAPTURE_ROLLING:
        return !stage && debug_roll_spawn(d,log_dir,exe,boot,window,arm_by);
    default:
        return false;
    }
}

bool linked_prepare(struct worker_link *l,struct debug_child *capture) {
    if (!l || l->parent_capture_fd ||
        (capture && (capture->fd<3 || capture->fd==l->parent_cooling_fd || debug_check(capture)!=1)) ||
        !worker_link_prepare(l)) return false;
    if (capture) l->parent_capture_fd=capture->fd;
    return true;
}

bool linked_bridge_prepare(struct linked_parent *b,struct worker_link *l,struct linux_providers *p) {
    if (!b || !l || b->health.cooling_fd!=l->parent_cooling_fd || !p || p->claim || p->drop || !p->valid || !p->recover ||
        p->bridge.fs || p->bridge.ino || b->pin.fs || b->pin.ino ||
        b->pinned_capture || b->parent.guard.peer || b->parent.guard.failed ||
        parent_tach_step(&b->health)!=GT_READY || !linux_bridge_prepare(&b->pin) ||
        !linked_prepare(l,b->capture)) return false;
    p->bridge=b->pin;
    return true;
}

static bool capture_alive(void *ctx) {
    struct linked_parent *b=ctx;
    if (!b->pinned_capture || b->capture!=b->pinned_capture) return false;
    int rc=debug_check(b->pinned_capture);
    if (b->pinned_capture->startup_seen) b->parent.startup_conflict=true;
    return rc==1;
}

/* Presence only. The parent must still validate the actual observation
 * and renew the independent protection lease before granting ownership. */
static bool supervision_bound(const struct linked_parent *b) {
    return b->health.read && b->watch.observe==parent_health_observe &&
           b->watch.protect && b->watch.trip;
}

static bool still_requested(void *ctx) {
    struct linked_parent *b=ctx;
    return supervision_bound(b) && owner_start_current(b->journal_dir,b->journal_path,&b->start) &&
        b->pinned_capture==b->capture && (!b->capture || debug_check(b->capture)==1);
}

bool linked_admission(struct linked_parent *b,uint64_t generation,uint32_t session,
                      uint64_t cutoff,struct uart_admission *out) {
    struct start_snapshot s;
    if (!b || !out || !cutoff || !session || session==8421221u || !generation ||
        b->parent.guard.failed || b->health.failed || !supervision_bound(b) ||
        !owner_start_snapshot(b->journal_dir,b->journal_path,&s) ||
        !owner_session_allowed(session,s.highest) || (b->health.epoch && s.epoch!=b->health.epoch) ||
        (b->parent.guard.peer && (!b->parent.guard.retired ||
         generation<=b->parent.guard.admission.generation ||
         s.highest!=b->parent.guard.admission.session || s.sequence<=b->start.sequence)) ||
        (s.restart && !b->parent.guard.peer)) return false;
    if ((b->capture && debug_check(b->capture)!=1) ||
        parent_tach_step(&b->health)!=GT_READY || !before_limit(cutoff)) return false;
    b->pinned_capture=b->capture;
    b->start=s;
    b->health.epoch=s.epoch;
    *out=b->approved=(struct uart_admission){s.epoch,generation,cutoff,session};
    return true;
}

bool linked_parent_run(struct linked_parent *b,struct worker_link *l,pid_t child,
                       struct uart_admission a,uint64_t lease,uint64_t end) {
    if (!b) return false;
    struct uart_parent *p=&b->parent;
    struct parent_health *h=&b->health;
    p->grant_current=still_requested;
    p->grant_ctx=b;
    p->capture_ctx=b;
    p->capture_alive=b->pinned_capture ? capture_alive : NULL;
    if (!l || l->parent_capture_fd!=(b->capture ? b->capture->fd : 0) || a.generation!=b->approved.generation || a.session!=b->approved.session ||
        a.until_ns!=b->approved.until_ns || a.epoch!=b->start.epoch || !owner_session_allowed(a.session,b->start.highest) || h->failed || a.epoch!=h->epoch || !a.epoch ||
        !supervision_bound(b) ||
        (!l->bound && !worker_link_parent(l,child,h)) ||
        l->parent!=getpid() || h->worker!=child || h->pulse!=l->slot ||
        !uart_parent_arm(p,child,l->fd[0],a,&b->source,b->pin,b->released,h)) {
        p->ctx=h;
        return uart_parent_run(p,b->watch,0,end);
    }
    if (!p->lease) return worker_link_run(l,p,h,b->watch,lease,end);
    return uart_parent_run(p,b->watch,lease,end);
}

bool linked_worker_arm(struct worker_link *l,struct device *v,struct linux_io *io,
                       const struct linux_providers *p,struct uart_admission a) {
    if (!l || !v || !p || !p->guard || !v->owner || p->owner!=v->owner ||
        v->owner->pid!=getpid() || v->owner->tripped || v->owner->custody ||
        v->owner->power.state!=INITIALIZING || v->owner->power.epoch!=a.epoch ||
        v->generation!=a.generation || v->image.id!=a.session || v->bus!=-1 ||
        v->held_uart || !l->bound || l->parent!=getppid() || l->fd[0]!=-1 ||
        v->pulse!=&l->writer || p->guard->pulse!=v->pulse ||
        l->writer.worker!=getpid() || !l->slot || l->writer.slot!=l->slot ||
        !atomic_load(&l->slot->at) ||
        !worker_link_history(l,&v->rail_history) ||
        !uart_guard_arm(p->guard,l->parent,l->fd[1],a) ||
        !linux_io_bind(&v->io,io,p)) {
        if (v && v->owner && v->owner->pid==getpid()) owner_trip(v->owner);
        return false;
    }
    return true;
}
