#define _GNU_SOURCE
#include "reactor.h"
#include "bound.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

enum { NR_SLICE=1024, NR_WAIT=10 };
static const char request[]="{\"jsonrpc\":\"2.0\",\"id\":\"2\",\"method\":\"getjobtemplate\",\"params\":null}\n";

static struct native_host *host(struct nr *r) { return r->gate.supervisor.host; }
static uint64_t now(struct nr *r) { return r->gate.supervisor.last.now; }

static bool stop(struct nr *r,enum nr_fault why)
{
    if (!r->fault) r->fault=why;
    struct sv *s=&r->gate.supervisor;
    if (s->phase>SV_EMPTY && s->phase<SV_HOLD)
        (void)sv_step(s,&s->last,(struct sv_event){.kind=SV_STOP});
    return false;
}

static bool descriptor(int fd)
{
    int io=fcntl(fd,F_GETFL), flags=fcntl(fd,F_GETFD);
    return io>=0 && (io&O_NONBLOCK) && flags>=0 && (flags&FD_CLOEXEC);
}

static bool refresh(const struct scheduler *s,uint64_t t)
{
    return s->authenticated && s->current.assignment && s->refresh_ms &&
           t-s->issued_ms>=s->refresh_ms;
}

static bool expired(uint64_t by,uint64_t t) { return by && t>=by; }

static bool check(struct nr *r)
{
    if (r->fault) return false;
    if (!tg_step(&r->gate,(struct sv_event){.kind=SV_TICK}) ||
        !tg_ready(&r->gate)) return stop(r,NR_GUARD);
    const struct scheduler *s=r->gate.serial.schedule;
    struct native_host *h=host(r);
    uint64_t t=now(r);
    if (t>UINT64_MAX-UINT32_MAX || expired(r->line_by,t) || expired(r->control_by,t) ||
        expired(r->pool_by,t) || expired(r->serial_by,t) || expired(r->drain_by,t))
        return stop(r,NR_DEADLINE);
    for(unsigned i=0;i<GP_PENDING;i++) {
        const struct gp_receipt *p=&h->pool.pending[i];
        if (p->request && (uint32_t)t-p->sent_ms>=r->ops.reply_ms)
            return stop(r,NR_DEADLINE);
    }
    /* Do not reset a pressure deadline for more incoming replacements. */
    if (s->waiting_job || refresh(s,t) || h->count) {
        if (!r->serial_by) r->serial_by=t+r->ops.write_ms;
    } else r->serial_by=0;
    if (r->template_due || (s->authenticated && h->pool.cursor<pl_count(h->ledger))) {
        if (!r->pool_by) r->pool_by=t+r->ops.write_ms;
    } else r->pool_by=0;
    return true;
}

static bool same_receipt(const struct gp_receipt *p,const struct gp_receipt *q)
{
    return p->request && p->request==q->request && p->pool==q->pool &&
           p->assignment==q->assignment && p->job_id==q->job_id &&
           p->difficulty==q->difficulty && p->epoch==q->epoch &&
           p->session==q->session && p->job==q->job && p->proof==q->proof &&
           p->height==q->height && p->sent_ms==q->sent_ms;
}

static bool eligible(struct nr *r,const struct nr_submit *bound)
{
    struct gp_pool *pool=&host(r)->pool;
    struct admission *a=&host(r)->host;
    const struct gp_receipt *q=&bound->receipt;
    const struct ad_job *j=&bound->job;
    const unsigned slot=q->job%AD_JOBS;
    if (q->pool!=pool->pool || q->pool!=j->pool || q->assignment!=j->assignment ||
        q->height!=j->height || q->difficulty!=j->difficulty || q->session!=j->session ||
        q->epoch!=j->epoch || q->job!=j->id || q->job!=pool->generations[slot] ||
        q->job_id!=pool->job_ids[slot]) return false;
    a->now_ms=(uint32_t)now(r);
    if (!ad_current(a,j)) return false;
    for (unsigned i=0;i<GP_PENDING;i++)
        if (same_receipt(&pool->pending[i],q)) return true;
    return false;
}

static bool launch_current(struct nr *r,const void *data,size_t n)
{
    const struct admission *a=&host(r)->host;
    const struct scheduler *s=r->gate.serial.schedule;
    struct gl_frame f;
    if (n!=GL_JOB_SIZE || !gl_read(data,n,&f) || f.kind!=GL_JOB ||
        f.session!=a->link.session || f.job!=a->link.issued ||
        f.job!=r->gate.serial.awaiting_start || f.id!=a->link.cutoff) return false;
    const struct ad_job *j=&a->jobs[f.job%AD_JOBS];
    uint32_t remaining=j->deadline_ms-(uint32_t)now(r);
    return !j->started && j->id==f.job && j->session==f.session && j->epoch==a->epoch &&
           j->height==a->height && j->pool==host(r)->pool.pool &&
           j->assignment==s->current.assignment && j->difficulty==s->current.difficulty &&
           j->deadline_ms==s->current.deadline_ms && now(r)<s->end_ms &&
           remaining && remaining<=INT32_MAX && !memcmp(j->work,f.data,GL_WORK);
}

/* The authoritative pending queues are scheduler, ledger and receiver.
 * Never retain bytes across turns once these owners have committed an ID. */
#include "idle.inc"

static bool emit(void *arg,enum output_kind kind,const void *data,size_t n)
{
    struct nr *r=arg; /* gate is the first member */
    bool pool=kind==OUT_SUBMIT;
    if (!pool && (r->drain_by || r->frame==UINT64_MAX)) return stop(r,NR_DRAIN);
    /* Final output gate may have run a synchronous ledger sync. */
    if (!check(r)) return false;
    /* An outstanding receive may invalidate permission or the job. If it
     * races final binding, never hold a bound JOB or submit line for retry. */
    if (kind==OUT_JOB || pool) {
        struct pollfd in[]={{r->pool,POLLIN|POLLRDHUP,0},{r->uart_in,POLLIN,0}};
        int ready=poll(in,2,0);
        if (ready<0 || ((in[0].revents|in[1].revents)&(POLLERR|POLLHUP|POLLNVAL|POLLRDHUP)))
            return stop(r,NR_IO);
        if (ready && !pool) return stop(r,NR_PROTOCOL);
        /* The latest scheduler deadline alone cannot cover an older
         * assignment retained across a non-clean replacement. */
        if (!check(r)) return false;
        if (pool) {
            const struct nr_submit *bound=data;
            if (!bound || n!=sizeof *bound || !bound->line || !bound->length ||
                bound->length>=GP_LINE) return stop(r,NR_PROTOCOL);
            if (!eligible(r,bound)) return stop(r,NR_DEADLINE);
        } else if (!launch_current(r,data,n)) return stop(r,NR_DEADLINE);

        /* Guard observations may themselves have taken time. No external
         * callbacks between this final check and the actual write. */
        if (!ready) ready=poll(in,2,0);
        if (ready<0 || ((in[0].revents|in[1].revents)&(POLLERR|POLLHUP|POLLNVAL|POLLRDHUP)))
            return stop(r,NR_IO);
        if (ready && !pool) return stop(r,NR_PROTOCOL);
        if (pool) {
            const struct nr_submit *bound=data;
            if (host(r)->pool.unwritten_request!=bound->receipt.request)
                return stop(r,NR_PROTOCOL);
            if (ready) {
                host(r)->pool.wait_request=bound->receipt.request;
                return false;
            }
            data=bound->line;
            n=bound->length;
        }
    }
    if (kind==OUT_QUERY) {
        int ready=query_writable(r);
        if (ready<0) return stop(r,NR_IO);
        if (!ready) return true; /* sender checks whether frame advanced */
    }
    if (pool) host(r)->pool.unwritten_request=0;
    ssize_t sent=pool ? send(r->pool,data,n,MSG_NOSIGNAL|MSG_DONTWAIT)
                      : write(r->uart_out,data,n);
    if (kind==OUT_QUERY && sent<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) {
        ++r->stats.query_pressure;
        return true;
    }
    if (sent<0 || (size_t)sent!=n) return stop(r,NR_UNCERTAIN);
    if (pool) {
        ++r->stats.submits;
        r->pool_by=0;
    } else {
        ++r->frame;
        if (kind==OUT_QUERY) {
            ++r->stats.query_writes;
            r->query_frame=r->frame;
            r->gate.serial.draining=true;
            r->gate.serial.ack_inflight=false;
        } else if (kind==OUT_JOB) ++r->stats.jobs;
        else ++r->stats.acks;
        const struct scheduler *s=r->gate.serial.schedule;
        /* Clean work can preempt a pending append. Its JOB must not
         * restart the blocked proof's serial pressure deadline. */
        if (kind!=OUT_QUERY && (kind==OUT_JOB ? !host(r)->count :
                (!s->waiting_job && !refresh(s,now(r))))) r->serial_by=0;
        r->stats.last_write_ms=now(r);
        r->drain_by=now(r)+r->ops.write_ms;
    }
    return true;
}

bool nr_attach(struct nr *r,struct scheduler *s,int in,int out,int pool,
               const struct nr_ops *ops)
{
    if (!r) return false;
    struct sigaction action;
    if (!s || !ops || !ops->empty || !ops->seed || !ops->write_ms || !ops->line_ms ||
        !ops->login_ms || !ops->reply_ms || ops->reply_ms>INT32_MAX ||
        !descriptor(in) || !descriptor(out) || !descriptor(pool) || pool==in || pool==out ||
        sigaction(SIGPIPE,NULL,&action) || action.sa_handler!=SIG_IGN ||
        !tg_ready(&r->gate) || r->gate.attached || r->fault ||
        s->authenticated || s->current.assignment || s->host!=host(r))
        return stop(r,NR_CONFIG);
    r->uart_in=in;
    r->uart_out=out;
    r->pool=pool;
    r->ops=*ops;
    if (!tg_attach(&r->gate,s,emit,ops->ack_ms,ops->rail_ms) || !check(r))
        return stop(r,NR_GUARD);
    r->control_by=now(r)+ops->login_ms;
    return true;
}

bool nr_reconnect(struct nr *r,int fd,uint64_t connection)
{
    if (!r || !r->gate.attached || !check(r)) return false;
    if (!descriptor(fd) || fd==r->pool || fd==r->uart_in || fd==r->uart_out)
        return stop(r,NR_CONFIG);
    if (!sd_reconnect(&r->gate.serial,connection)) return stop(r,NR_PROTOCOL);
    r->stats.discarded_partial+=r->used!=0;
    ++r->stats.reconnects;
    r->used=0;
    r->line_by=r->pool_by=0;
    r->template_due=false;
    r->pool=fd;
    r->control_by=now(r)+r->ops.login_ms;
    return check(r);
}

static bool line(struct nr *r)
{
    struct scheduler *s=r->gate.serial.schedule;
    size_t n=r->used;
    if (n && r->line[n-1]=='\r') --n;
    struct gpp_message parsed;
    if (!gpp_parse(r->line,n,&parsed) || (r->template_due && parsed.kind==GPP_TEMPLATE))
        return stop(r,NR_PROTOCOL);
    uint8_t seed[8]={0};
    if ((parsed.kind==GPP_JOB || parsed.kind==GPP_TEMPLATE) &&
        !r->ops.seed(r->ops.ctx,seed)) return stop(r,NR_ENTROPY);
    if (!check(r)) return false;
    int rc=sc_line(s,s->connection,r->line,n,now(r),seed,NULL);
    if (rc==SC_ERROR || rc==SC_OLD_CONNECTION) return stop(r,NR_PROTOCOL);
    if (rc==SC_REQUEST_TEMPLATE) r->template_due=true;
    if (rc==SC_QUEUED) r->control_by=0;
    ++r->stats.lines;
    r->line_by=0;
    r->used=0;
    return true;
}

static bool input(struct nr *r,bool pool)
{
    uint8_t bytes[NR_SLICE];
    ssize_t n=read(pool?r->pool:r->uart_in,bytes,sizeof bytes);
    if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return true;
    if (n<=0) return stop(r,NR_IO);
    if (!pool) {
        r->stats.serial_rx+=(unsigned)n;
        struct sv_event e={.kind=SV_RX,.bytes=bytes,.n=(size_t)n};
        if (!tg_step(&r->gate,e)) return stop(r,NR_PROTOCOL);
    } else {
        r->stats.pool_rx+=(unsigned)n;
        for(ssize_t i=0;i<n;i++) {
            if (bytes[i]=='\n') {
                if (!line(r)) return false;
            } else {
                if (!r->used) r->line_by=now(r)+r->ops.line_ms;
                if (!bytes[i] || r->used==sizeof r->line) return stop(r,NR_PROTOCOL);
                r->line[r->used++]=(char)bytes[i];
            }
        }
    }
    return check(r);
}

static bool drain(struct nr *r)
{
    if (!r->drain_by) return true;
    struct nr_receipt rec={0};
    int rc=r->ops.empty(r->ops.ctx,&rec);
    if (!check(r)) return false;
    if (!rc) return true;
    if (rc<0 || rec.session!=host(r)->serial.session || rec.frame!=r->frame ||
        rec.observed_ms<r->stats.last_write_ms || rec.observed_ms>now(r) ||
        !sd_drain(&r->gate.serial)) return stop(r,NR_DRAIN);
    if (r->query_frame==rec.frame) {
        ++r->stats.query_drained;
        r->query_frame=0;
    }
    r->stats.drained_ms=rec.observed_ms;
    r->drain_by=0;
    return true;
}

static bool want_serial(struct nr *r)
{
    const struct dispatch *d=&r->gate.serial;
    return r->serial_by && !d->draining && !d->core_due && !d->core_active &&
           (host(r)->count || !d->awaiting_start);
}

static bool writable_pool(struct nr *r)
{
    if (r->template_due) return true;
    for (unsigned i=0;i<GP_PENDING;i++)
        if (!host(r)->pool.pending[i].request) return true;
    return false;
}

static bool pool_output(struct nr *r)
{
    if (!check(r)) return false;
    if (r->template_due) {
        ssize_t n=send(r->pool,request,sizeof request-1,MSG_NOSIGNAL|MSG_DONTWAIT);
        if (n!=(ssize_t)sizeof request-1) return stop(r,NR_UNCERTAIN);
        r->template_due=false;
        r->pool_by=0;
        return true;
    }
    struct gp_pool *p=&host(r)->pool;
    p->unwritten_request=p->next_id;
    int rc=out_submit(&r->gate.serial.transport);
    p->unwritten_request=0;
    if (rc==GP_ERROR || rc==GP_UNKNOWN) return stop(r,NR_UNCERTAIN);
    if (rc==GP_SUPPRESSED) {
        ++r->stats.suppressed;
        r->pool_by=0;
    }
    return true;
}

static bool serial_output(struct nr *r)
{
    const struct scheduler *s=r->gate.serial.schedule;
    uint8_t seed[8]={0};
    if (!host(r)->count && !s->waiting_job &&
        !r->ops.seed(r->ops.ctx,seed)) return stop(r,NR_ENTROPY);
    if (tg_write(&r->gate,seed)==SD_ERROR) return stop(r,NR_GUARD);
    return true;
}

enum { FROM_UART, TO_UART, POOL, STORE, NFDS };
static int ready(struct nr *r,struct pollfd fd[NFDS],int wait)
{
    bool complete=!r->used && !host(r)->serial.used;
    int pending=pl_wait_fd(host(r)->ledger);
    fd[STORE]=(struct pollfd){.fd=pending,.events=POLLIN};
    fd[FROM_UART]=(struct pollfd){.fd=r->uart_in,.events=POLLIN};
    fd[TO_UART]=(struct pollfd){.fd=r->uart_out,
        .events=(complete && (pending<0 || pl_parked(host(r)->ledger) || sd_replace(&r->gate.serial)) && want_serial(r))?POLLOUT:0};
    fd[POOL]=(struct pollfd){.fd=r->pool,.events=POLLIN|POLLRDHUP};
    if (complete && r->pool_by && writable_pool(r)) fd[POOL].events|=POLLOUT;
    int rc=poll(fd,NFDS,wait);
    if (rc<0) return errno==EINTR?0:-1;
    for (int i=0;i<NFDS;i++)
        if (fd[i].revents&(POLLHUP|POLLERR|POLLNVAL|POLLRDHUP)) return -1;
    return rc;
}

static int wait_limit(struct nr *r,unsigned wait)
{
    uint64_t t=now(r);
    uint64_t limits[]={r->line_by,r->control_by,r->pool_by,r->serial_by,r->drain_by,
        r->gate.serial.ack_by,r->gate.serial.core_due?r->gate.serial.rail_by:0,
        r->gate.serial.core_active?r->gate.serial.rail_limit:0,
        r->gate.serial.awaiting_start?r->gate.serial.start_by:0};
    if (wait>NR_WAIT) wait=NR_WAIT;
    for (size_t i=0;i<sizeof limits/sizeof *limits;i++)
        if (limits[i] && limits[i]>t && limits[i]-t<wait)
            wait=(unsigned)(limits[i]-t);
    for (unsigned i=0;i<GP_PENDING;i++) {
        const struct gp_receipt *p=&host(r)->pool.pending[i];
        if (!p->request) continue;
        uint32_t age=(uint32_t)t-p->sent_ms;
        if (age>=r->ops.reply_ms) return 0;
        if (r->ops.reply_ms-age<wait) wait=r->ops.reply_ms-age;
    }
    if (r->query_at && r->query_at<=t) return 0;
    if (r->query_at && r->query_at-t<wait) wait=(unsigned)(r->query_at-t);
    const struct tq_host *q=&r->gate.query;
    if (q->session && q->issued) {
        /* Once matched, the prior lower bound expires no later than
         * a pending successor's request. Avoid deadline addition wrap. */
        uint64_t from=q->received?q->lower:q->requested;
        if (t<from || t-from>=TQ_EXPIRY) return 0;
        uint64_t left=TQ_EXPIRY-(t-from);
        if (left<wait) wait=(unsigned)left;
    }
    return (int)wait;
}

#include "sender.inc"

bool nr_once(struct nr *r,unsigned wait)
{
    if (!r || !r->gate.attached || !check(r) || !drain(r)) return false;
    ++r->stats.turns;
    struct pollfd fd[NFDS];
    if (ready(r,fd,wait_limit(r,wait))<0) return stop(r,NR_IO);
    if ((fd[STORE].revents&POLLIN) && pl_collect(host(r)->ledger)==GL_ERROR)
        return stop(r,NR_IO);
    if (!check(r)) return false;
    /* Each input has a bounded quantum. An unread or partial notification
     * may invalidate work, so wait for another turn before authorizing TX. */
    if ((fd[POOL].revents&POLLIN) && !input(r,true)) return false;
    if ((fd[FROM_UART].revents&POLLIN) && !input(r,false)) return false;
    if (!check(r)) return false;
    if (ready(r,fd,0)<0) return stop(r,NR_IO);
    if (r->used || host(r)->serial.used ||
        ((fd[FROM_UART].revents|fd[POOL].revents)&POLLIN)) return opportunity(r,false);
    /* Only after complete, quiescent input and successful guard checks.
     * One preview per active rail read. Normal nh_process still owns the
     * head, full eligibility recheck, verdict, ACK and release. */
    if (r->rail_stage && r->gate.serial.core_active && host(r)->count &&
        r->gate.serial.schedule->authenticated &&
        r->rail_previewed!=r->gate.serial.rail_start) {
        r->rail_previewed=r->gate.serial.rail_start;
        if (!nh_stage(host(r),now(r))) return stop(r,NR_IO);
    }
    /* The writer can service one more row only after durable completion.
     * This never changes the first receipt's deadline or sends a frame. */
    if (r->rail_stage && r->rail_next && r->gate.serial.core_active &&
        r->gate.serial.schedule->authenticated && host(r)->count>=2 &&
        r->rail_next_at!=r->gate.serial.rail_start &&
        pl_inflight(host(r)->ledger) && pl_wait_fd(host(r)->ledger)<0) {
        r->rail_next_at=r->gate.serial.rail_start;
        if (!nh_stage_next(host(r),now(r))) return stop(r,NR_IO);
    }
    if (want_serial(r)) {
        if (!(fd[TO_UART].revents&POLLOUT)) ++r->stats.serial_pressure;
        else if (!serial_output(r)) return false;
    }
    /* Re-poll after verification or ledger work. */
    if (!check(r)) return false;
    if (ready(r,fd,0)<0) return stop(r,NR_IO);
    if (r->pool_by && !((fd[FROM_UART].revents|fd[POOL].revents)&POLLIN)) {
        if (!(fd[POOL].revents&POLLOUT)) ++r->stats.pool_pressure;
        else if (!pool_output(r)) return false;
    }
    return check(r) && opportunity(r,true);
}
