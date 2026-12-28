#define _GNU_SOURCE
#include "uart_guard.h"
#include "worker_pulse.h"
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/sysmacros.h>
#include <time.h>
#include "awake.h"
#include <unistd.h>

enum { WINDOW_NS=10000000 };
struct packet {
    uint64_t epoch,generation,end;
    uint32_t session,step;
    int32_t uart,bus;
    uint32_t reserved;
    uint32_t reply;
};
_Static_assert(sizeof(struct packet)==48,"local packet layout");
static uint64_t stamp(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        (uint64_t)t.tv_sec>(UINT64_MAX-999999999)/1000000000) return 0;
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
bool uart_guard_pair(int pair[2]) {
    int on=1;
    if (!pair || socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0,pair)) return false;
    for (int i=0;i<2;i++) if (setsockopt(pair[i],SOL_SOCKET,SO_PASSCRED,&on,sizeof on)) {
        close(pair[0]); close(pair[1]);
        pair[0]=pair[1]=-1;
        return false;
    }
    return true;
}
static bool fail(struct uart_guard *g) {
    if (g) g->failed=true;
    return false;
}
bool uart_guard_arm(struct uart_guard *g,pid_t peer,int channel,struct uart_admission a) {
    uint64_t now=stamp();
    if (!g || g->failed || peer<=1 || peer==getpid() || channel<3 || !a.epoch ||
        !now || now>=a.until_ns || a.generation<=g->admission.generation ||
        a.session<=g->admission.session || (g->peer && (!g->retired ||
        peer!=g->peer || channel!=g->channel || a.epoch!=g->admission.epoch))) return fail(g);
    *g=(struct uart_guard){.pulse=g->pulse,.peer=peer,.channel=channel,.admission=a,.uart=-1};
    return true;
}
bool uart_parent_arm(struct uart_parent *p,pid_t child,int channel,struct uart_admission a,
                     const struct g1_custody *source,struct bridge_pin pin,bridge_observe observe,void *ctx) {
    if (!p) return false;
    if (!pin.ino || !observe || !source || source->failed || source->checks || source->child || p->scan.failed ||
        !source->external.valid || source->executable<0 || !source->tty_ino ||
        (p->guard.peer && (p->pin.fs!=pin.fs || p->pin.ino!=pin.ino || p->observe!=observe || p->ctx!=ctx ||
         source->executable!=p->scan.executable ||
         source->tty_fs!=p->scan.tty_fs || source->tty_ino!=p->scan.tty_ino ||
         source->external.valid!=p->scan.external.valid || source->external.ctx!=p->scan.external.ctx)) ||
        !uart_guard_arm(&p->guard,child,channel,a)) return fail(&p->guard);
    p->pin=pin;
    p->observe=observe;
    p->ctx=ctx;
    p->before=*source;
    p->scan=*source;
    p->release=*source;
    return true;
}
static bool receive(struct uart_guard *g,struct packet *q) {
    union { struct cmsghdr align; unsigned char bytes[CMSG_SPACE(sizeof(struct ucred))]; } buf;
    struct iovec iov={q,sizeof *q};
    struct msghdr m={.msg_iov=&iov,.msg_iovlen=1,.msg_control=buf.bytes,.msg_controllen=sizeof buf};
    ssize_t n=recvmsg(g->channel,&m,MSG_DONTWAIT|MSG_CMSG_CLOEXEC);
    if (n<0) return false;
    struct ucred id={0};
    unsigned count=0;
    for (struct cmsghdr *h=CMSG_FIRSTHDR(&m);h;h=CMSG_NXTHDR(&m,h)) {
        if (h->cmsg_level==SOL_SOCKET && h->cmsg_type==SCM_RIGHTS) {
            size_t bytes=h->cmsg_len-CMSG_LEN(0);
            for (size_t i=0;i+sizeof(int)<=bytes;i+=sizeof(int)) {
                int fd; memcpy(&fd,CMSG_DATA(h)+i,sizeof fd); close(fd);
            }
        }
        if (h->cmsg_level==SOL_SOCKET && h->cmsg_type==SCM_CREDENTIALS &&
            h->cmsg_len==CMSG_LEN(sizeof id)) memcpy(&id,CMSG_DATA(h),sizeof id);
        count++;
    }
    return n==sizeof *q && !(m.msg_flags&(MSG_TRUNC|MSG_CTRUNC)) && count==1 &&
           id.pid==g->peer && id.uid==getuid() && id.gid==getgid();
}
static bool valid_fd(struct uart_guard *g,int fd) {
    return g->step==0 ? fd==-1 : fd>3 && (g->step==1 || fd==g->uart);
}
static bool timely(uint64_t end) {
    uint64_t t=stamp();
    return t && t<end && end-t<=WINDOW_NS;
}
static bool parent_release(struct uart_parent *p);
static bool serve(struct uart_parent *p) {
    if (p && p->guard.step==3) return parent_release(p);
    if (!p) return false;
    struct uart_guard *g=&p->guard;
    struct packet q;
    if (!g->granted) {
        if (g->failed || !g->peer || g->step || !receive(g,&q) || q.reply ||
            q.epoch!=g->admission.epoch || q.generation!=g->admission.generation ||
            q.session!=g->admission.session || q.step || q.bus!=-1 || q.uart!=-1 || q.reserved ||
            q.end>p->lease || q.end>g->admission.until_ns || !timely(q.end) ||
            !paired_check(&p->before,g->peer,-1,-1,p->pin) ||
            (p->grant_current && !p->grant_current(p->grant_ctx)) || !timely(q.end)) return fail(g);
        q.reply=1;
        if (send(g->channel,&q,sizeof q,MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof q) return fail(g);
        g->granted=true;
        return true;
    }
    if (g->failed || !g->peer || g->step>=3 || !receive(g,&q) || q.reply ||
        q.epoch!=g->admission.epoch || q.generation!=g->admission.generation ||
        q.session!=g->admission.session || q.step!=g->step+1 || !valid_fd(g,q.uart) ||
        q.bus<=3 || q.bus==q.uart || q.reserved || (g->step && q.bus!=g->bus) ||
        q.end>p->lease || q.end>g->admission.until_ns || !timely(q.end) ||
        !paired_check(&p->scan,g->peer,q.uart,q.bus,p->pin) || !timely(q.end)) return fail(g);
    q.reply=1;
    if (send(g->channel,&q,sizeof q,MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof q) return fail(g);
    g->step++; g->uart=q.uart; g->bus=q.bus;
    return true;
}
static bool parent_release(struct uart_parent *p) {
    struct uart_guard *g=&p->guard;
    struct packet q;
    if (!p->observe || g->failed || g->retired || g->step!=3 || p->scan.failed ||
        p->scan.checks!=3 || p->release.checks || !receive(g,&q) || q.reply ||
        q.epoch!=g->admission.epoch || q.generation!=g->admission.generation ||
        q.session!=g->admission.session || q.step!=4 || q.uart!=-1 || q.bus!=-1 || q.reserved ||
        q.end>p->lease || !timely(q.end) || !paired_check(&p->release,g->peer,-1,-1,p->pin)) return fail(g);
    uint64_t begin=stamp();
    if (!begin || begin>=q.end) return fail(g);
    uint64_t seen=p->observe(p->ctx,g->peer,&g->admission);
    uint64_t now=stamp();
    if (seen<begin || seen>now || now>=q.end) return fail(g);
    q.reply=1;
    /* Successful send commits the parent. The worker checks receipt time. */
    if (!timely(q.end) ||
        send(g->channel,&q,sizeof q,MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof q) return fail(g);
    g->retired=true;
    return true;
}
enum { PARENT_NS=20000000, POLL_NS=4000000, SAMPLE_NS=2000000 };
static bool stop_parent(struct uart_parent *p) {
    p->guard.failed=true;
    if (!p->trip_requested && p->watch.trip) {
        p->trip_requested=true;
        p->trip_accepted=p->watch.trip(p->ctx);
    }
    return false;
}
static void check_capture(struct uart_parent *p) {
    /* Preserve the first loss step, but still drain late startup warnings. */
    if (p->guard.granted && p->capture_alive &&
        !p->capture_alive(p->capture_ctx) && !p->capture_lost) {
        p->capture_lost=true;
        p->capture_loss_step=p->guard.step;
    }
}
static bool refresh(struct uart_parent *p) {
    struct uart_guard *g=&p->guard;
    uint64_t now=awake_sample(&p->awake),cap=p->end;
    if (!now || now>=p->lease || now>=cap || now>UINT64_MAX-PARENT_NS ||
        (g->step<3 && now>=g->admission.until_ns)) return false;
    if (cap>now+PARENT_NS) cap=now+PARENT_NS;
    if (g->step<3 && cap>g->admission.until_ns) cap=g->admission.until_ns;
    uint64_t sampled=0;
    uint64_t evidence=p->watch.observe(p->ctx,g->peer,&g->admission,
        g->retired?DROPPED:(enum bridge_stage)g->step,
        g->step && !g->retired?g->bus:-1,g->step>=2 && !g->retired?g->uart:-1,&sampled);
    if (cap>evidence) cap=evidence;
    uint64_t at=awake_sample(&p->awake);
    if (!sampled || sampled>at || at-sampled>SAMPLE_NS || at<now || at>=p->lease || at>=cap ||
        !p->watch.protect(p->ctx,p->lease,cap)) return false;
    uint64_t done=awake_sample(&p->awake);
    if (done<at || done>=p->lease || done>=cap) return false;
    p->lease=cap;
    return true;
}
bool uart_parent_idle(struct uart_parent *p) {
    if (!p) return false;
    if (p->guard.retired) check_capture(p);
    if (p->startup_conflict || p->guard.failed || !p->guard.retired || !p->watch.observe || !refresh(p))
        return stop_parent(p);
    struct pollfd fd={p->guard.channel,POLLIN,0};
    if (poll(&fd,1,0)!=0) return stop_parent(p);
    return true;
}
bool uart_parent_run(struct uart_parent *p,struct parent_watch w,uint64_t lease,uint64_t end) {
    if (!p) return false;
    if (!p->watch.trip) p->watch=w;
    struct uart_guard *g=&p->guard;
    uint64_t now=stamp();
    if (!w.observe || !w.protect || !w.trip || p->watch.observe!=w.observe ||
        p->watch.protect!=w.protect || p->watch.trip!=w.trip ||
        g->failed || g->retired || g->step || !g->peer || !now || lease<=now ||
        lease-now>PARENT_NS || end<=now || (p->lease && (lease!=p->lease || end!=p->end)))
        return stop_parent(p);
    p->lease=lease;
    p->end=end;
    while (!g->retired) {
        check_capture(p);
        if (p->startup_conflict || !refresh(p)) return stop_parent(p);
        now=stamp();
        if (!now || now>=p->lease) return stop_parent(p);
        uint64_t wait=p->lease-now;
        if (wait>POLL_NS) wait=POLL_NS;
        struct timespec limit={0,(long)wait};
        struct pollfd fd={g->channel,POLLIN,0};
        int n=ppoll(&fd,1,&limit,NULL);
        if (!n) continue;
        check_capture(p);
        if (p->startup_conflict || n!=1 || fd.revents!=POLLIN || !serve(p)) return stop_parent(p);
    }
    check_capture(p);
    if (p->startup_conflict) return stop_parent(p);
    return true;
}
static bool ready(struct uart_guard *g) {
    uint64_t now=stamp();
    return g && !g->failed && !g->retired && !g->step && g->channel>=3 &&
           g->peer>1 && getppid()==g->peer && now && now<g->admission.until_ns;
}
int uart_guard_grant(struct uart_guard *g) {
    if (!ready(g) || g->claimed || g->granted) goto bad;
    struct packet q={g->admission.epoch,g->admission.generation,g->grant_end,
                     g->admission.session,0,-1,-1,0,0};
    if (!g->grant_end) {
        uint64_t now=stamp();
        if (!now || now>=g->admission.until_ns || now>UINT64_MAX-WINDOW_NS) goto bad;
        q.end=now+WINDOW_NS;
        if (q.end>g->admission.until_ns) q.end=g->admission.until_ns;
        if (send(g->channel,&q,sizeof q,MSG_DONTWAIT|MSG_NOSIGNAL)!=sizeof q) goto bad;
        g->grant_end=q.end;
        return 0;
    }
    if (!timely(q.end)) goto bad;
    struct pollfd fd={g->channel,POLLIN,0};
    int n=poll(&fd,1,0);
    if (!n) return 0;
    struct packet reply;
    q.reply=1;
    if (n!=1 || fd.revents!=POLLIN || !receive(g,&reply) ||
        memcmp(&reply,&q,sizeof q) || !ready(g) || !timely(q.end)) goto bad;
    g->granted=true;
    return 1;
bad:
    fail(g);
    return -1;
}
bool uart_guard_consume(struct uart_guard *g) {
    if (!ready(g) || !g->granted || g->claimed || !timely(g->grant_end)) return fail(g);
    g->claimed=true;
    return true;
}
static bool exchange(struct uart_guard *g,dev_t tty,int fd,int bus,bool release) {
    uint64_t now=stamp();
    if (!g || !g->claimed || g->failed || g->peer<=1 || getppid()!=g->peer || g->retired ||
        !now || now>UINT64_MAX-WINDOW_NS) return fail(g);
    if (release) {
        if (g->step!=3 || fd!=-1) return fail(g);
    } else if (g->step>=3 || now>=g->admission.until_ns || tty!=makedev(4,65) ||
               bus<=3 || bus==fd || bus==g->channel || (g->step && bus!=g->bus) ||
               fd==g->channel || !valid_fd(g,fd)) return fail(g);
    uint64_t end=release ? now+WINDOW_NS : g->admission.until_ns;
    if (end-now>WINDOW_NS) end=now+WINDOW_NS;
    struct packet q={g->admission.epoch,g->admission.generation,end,g->admission.session,g->step+1,fd,bus,0,0},r;
    if (send(g->channel,&q,sizeof q,MSG_NOSIGNAL|MSG_DONTWAIT)!=sizeof q) return fail(g);
    now=stamp();
    if (!now || now>=end) return fail(g);
    struct timespec remaining={0,(long)(end-now)};
    struct pollfd p={.fd=g->channel,.events=POLLIN};
    q.reply=1;
    if (ppoll(&p,1,&remaining,NULL)!=1 || p.revents!=POLLIN || !receive(g,&r) ||
        memcmp(&r,&q,sizeof r) || getppid()!=g->peer || !timely(end)) return fail(g);
    if (g->pulse && !pulse_publish(g->pulse)) return fail(g);
    if (release) g->retired=true;
    else { g->step++; g->uart=fd; g->bus=bus; }
    return true;
}
bool uart_guard_request(struct uart_guard *g,dev_t tty,int fd,int bus) {
    return exchange(g,tty,fd,bus,false);
}
bool uart_guard_retire(struct uart_guard *g,uint64_t epoch,uint64_t gen,uint32_t session) {
    if (!g || g->failed || g->retired || g->step!=3 || epoch!=g->admission.epoch ||
        gen!=g->admission.generation || session!=g->admission.session) return fail(g);
    return exchange(g,0,-1,-1,true);
}
