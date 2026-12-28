#define _POSIX_C_SOURCE 200809L
#include "tp_pool.h"
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Wire dialect and request numbering follow the native reactor. The tuned
 * reader used a 120 s pending receipt limit. Neither slow replies nor a
 * failed connection authorize retransmission of an uncertain submission. */
static const char initial[]="{\"jsonrpc\":\"2.0\",\"id\":\"2\",\"method\":\"getjobtemplate\",\"params\":null}\n";
enum { VALID_MS=60000, CONTROL_MS=5000, LINE_MS=1000, WRITE_MS=300, REPLY_MS=120000 };

static uint64_t now_ms(void)
{
    struct timespec ts;
    return clock_gettime(CLOCK_MONOTONIC,&ts) || ts.tv_sec<0 ? 0 :
           (uint64_t)ts.tv_sec*1000+(uint64_t)ts.tv_nsec/1000000;
}

void tp_close(struct tp_pool *p)
{
    if (p && p->opened) {
        close(p->fd);
        p->fd=-1;
        p->authenticated=p->opened=false;
    }
}

static int fail(struct tp_pool *p)
{
    if (p) { p->failed=true; tp_close(p); }
    return -1;
}

int tp_open(struct tp_pool *p,const struct pool_settings *s,uint64_t generation,uint64_t deadline)
{
    if (!p || !s || p->opened || p->generation || p->failed || !generation) return -1;
    *p=(struct tp_pool){.generation=generation,.next_id=1000,.slot=GP_PENDING};
    p->fd=g1_pool_open((const struct sockaddr *)&s->address,s->length,&s->login,deadline);
    if (p->fd<0) return fail(p);
    p->opened=true;
    uint64_t t=now_ms();
    if (!t || t>=deadline) return fail(p);
    p->control_by=t+CONTROL_MS;
    return 0;
}

short tp_events(const struct tp_pool *p)
{
    return p && p->opened ? POLLIN | (p->queued && !p->used ? POLLOUT : 0) : 0;
}

static bool valid(uint32_t deadline,uint64_t now)
{
    uint32_t delta=deadline-(uint32_t)now;
    return delta && delta<=VALID_MS;
}

static bool same(const struct gp_job *a,const struct gp_job *b)
{
    return a->height==b->height && a->difficulty==b->difficulty &&
           a->job_id==b->job_id && !memcmp(a->header,b->header,sizeof a->header);
}

static void sent_or_cancel(struct tp_pool *p,struct tp_event *e,uint64_t now,bool canceled)
{
    struct tp_pending *q=&p->pending[p->slot];
    e->request=q->request;
    e->token=q->token;
    e->at_ms=now;
    e->sent=!canceled;
    e->canceled=canceled;
    if (canceled) *q=(struct tp_pending){0};
    else q->by=now+REPLY_MS;
    p->slot=GP_PENDING;
    p->offset=p->queued=0;
    p->write_by=0;
}

static int notification(struct tp_pool *p,struct gpp_message *m,struct tp_event *e,uint64_t now)
{
    if (m->kind==GPP_TEMPLATE) {
        if (!p->template_pending || (p->queued && p->slot==GP_PENDING)) return fail(p);
        p->template_pending=false;
        if (p->notified) return 0;
    } else p->notified=true;
    struct gp_job *last=p->live?&p->jobs[p->live-1]:NULL;
    if (last && m->job.height<last->height) return fail(p);
#ifdef REPLACE_RUN
    /* Preserve the wire field separately from the conservative host
     * decision. Compute before notification may retire live records. */
    e->policy=(m->clean_present?1u:0u)|(m->clean?2u:0u)|
        (!last?4u:0u)|(!m->job.job_id?8u:0u)|
        (last && last->height!=m->job.height?16u:0u)|
        (p->live==TP_LIVE?32u:0u)|(m->kind==GPP_TEMPLATE?64u:0u);
    for(unsigned i=0;i<p->live;i++)
        if(p->jobs[i].job_id==m->job.job_id) e->policy|=128u;
#endif
    bool clean=!last || !m->job.job_id || !m->clean_present || m->clean ||
               m->job.height!=last->height;
    if (!clean && same(last,&m->job) && valid(last->deadline_ms,now)) return 0;
    for (unsigned i=0; !clean && i<p->live; ++i)
        if (p->jobs[i].job_id==m->job.job_id) clean=true;
    /* Never overwrite a live eligibility record without informing caller. */
    if (p->live==TP_LIVE) clean=true;
    if (clean) {
        p->live=0;
        if (p->queued && p->slot<GP_PENDING) {
            if (p->offset) return fail(p);
            sent_or_cancel(p,e,now,true);
        }
    }
    if (p->sequence==UINT64_MAX) return fail(p);
    m->job.pool=p->generation;
    m->job.assignment=++p->sequence;
    m->job.deadline_ms=(uint32_t)(now+VALID_MS);
    p->jobs[p->live++]=m->job;
    p->control_by=0;
    e->kind=m->kind;
    e->clean=clean;
    e->job=m->job;
    e->at_ms=now;
    return 1;
}

static int line(struct tp_pool *p,struct tp_event *e,size_t n,uint64_t t)
{
    struct gpp_message m;
    if (n && p->rx[n-1]=='\r') --n;
    if (!gpp_parse(p->rx,n,&m)) return fail(p);
    if (!p->authenticated) {
        if (m.kind!=GPP_LOGIN) return fail(p);
        p->authenticated=p->template_pending=true;
        p->control_by=t+CONTROL_MS;
        memcpy(p->tx,initial,sizeof initial-1);
        p->queued=sizeof initial-1;
        p->write_by=t+WRITE_MS;
        e->kind=GPP_LOGIN;
        e->at_ms=t;
        return 1;
    }
    if (m.kind==GPP_JOB || m.kind==GPP_TEMPLATE) return notification(p,&m,e,t);
    if (m.kind!=GPP_ACCEPT && m.kind!=GPP_REJECT && m.kind!=GPP_STALE) return fail(p);
    for (unsigned i=0;i<GP_PENDING;i++) {
        struct tp_pending *q=&p->pending[i];
        if (!q->request || !q->by) continue;
        char id[11];
        snprintf(id,sizeof id,"%" PRIu32,q->request);
        if (strcmp(m.id,id)) continue;
        e->kind=m.kind;
        e->token=q->token;
        e->request=q->request;
        e->at_ms=t;
        *q=(struct tp_pending){0};
        return 1;
    }
    /* Unmatched IDs and duplicate replies never earn credit. */
    return fail(p);
}

static bool healthy(struct tp_pool *p,uint64_t t)
{
    if (!t || (p->line_by && t>=p->line_by) || (p->write_by && t>=p->write_by) ||
        (p->control_by && t>=p->control_by)) return false;
    for (unsigned i=0;i<GP_PENDING;i++)
        if (p->pending[i].by && t>=p->pending[i].by) return false;
    return true;
}

int tp_pump(struct tp_pool *p,struct tp_event *e)
{
    if (!p || !e || !p->opened) return -1;
    *e=(struct tp_event){0};
    uint64_t t=now_ms();
    if (!healthy(p,t)) return fail(p);
    /* Input first, including fragments. At most one read and one write.
     * Drain all already-buffered lines before releasing a pending proof. */
    bool read_once=false;
    for (;;) {
        char *lf=memchr(p->rx,'\n',p->used);
        if (lf) {
            unsigned n=(unsigned)(lf-p->rx);
            int rc=line(p,e,n,t);
            if (rc<0) return rc;
            p->used-=n+1;
            memmove(p->rx,lf+1,p->used);
            p->line_by=p->used?t+LINE_MS:0;
            if (rc) return rc;
            continue;
        }
        if (p->used==sizeof p->rx) return fail(p);
        if (read_once) return 0;
        ssize_t n=recv(p->fd,p->rx+p->used,sizeof p->rx-p->used,MSG_DONTWAIT);
        if (!n) return fail(p);
        if (n<0) {
            if (errno==EINTR) return 0;
            if (errno!=EAGAIN && errno!=EWOULDBLOCK) return fail(p);
            break;
        }
        if (!p->used) p->line_by=t+LINE_MS;
        p->used+=(unsigned)n;
        read_once=true;
    }
    if (!p->queued || p->used) return 0;
    t=now_ms();
    if (!healthy(p,t)) return fail(p);
    if (p->slot<GP_PENDING && !valid(p->expires,t)) {
        if (p->offset) return fail(p);
        sent_or_cancel(p,e,t,true);
        return 1;
    }
    ssize_t n=send(p->fd,p->tx+p->offset,p->queued-p->offset,MSG_DONTWAIT|MSG_NOSIGNAL);
    if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR)) return 0;
    if (n<=0) return fail(p);
    p->offset+=(unsigned)n;
    if (p->offset<p->queued) return 0;
    t=now_ms();
    if (!t) return fail(p);
    if (p->slot<GP_PENDING) {
        sent_or_cancel(p,e,t,false);
        return 1;
    }
    p->offset=p->queued=0;
    p->write_by=0;
    return 0;
}

static uint64_t be(const uint8_t *data, unsigned n)
{
    uint64_t x=0;
    while (n--) x=(x<<8)|*data++;
    return x;
}

/* Exact decimal serialization including nonces above 2^53. */
static size_t result_json(char *line, const struct gp_receipt *r, const uint8_t *proof)
{
    size_t used=0;
#define ADD(...) do { \
    int n=snprintf(line+used,GP_LINE-used,__VA_ARGS__); \
    if (n<0 || (size_t)n>=GP_LINE-used) return 0; \
    used+=(size_t)n; \
} while (0)
    ADD("{\"jsonrpc\":\"2.0\",\"method\":\"submit\",\"id\":\"%" PRIu32
        "\",\"params\":{\"edge_bits\":32,\"nonce\":%" PRIu64 ",\"pow\":[",
        r->request,be(proof+4,8));
    for (unsigned i=0;i<42;i++)
        ADD("%s%" PRIu64,i ? "," : "",be(proof+12+4*i,4));
    ADD("],\"height\":%" PRIu32 ",\"job_id\":%" PRIu64 "}}\n",r->height,r->job_id);
#undef ADD
    return used;
}

int tp_submit(struct tp_pool *p,const struct gp_job *j,const uint8_t proof[186],
              uint64_t token,uint32_t *request)
{
    if (!p || !p->opened || !j || !proof || !request) return -1;
    *request=0;
    uint64_t t=now_ms();
    if (!healthy(p,t) || p->next_id>99999999u) return fail(p);
    if (!p->authenticated || j->pool!=p->generation || !valid(j->deadline_ms,t)) return -2;
    const struct gp_job *origin=NULL;
    for (unsigned i=0;i<p->live;i++)
        if (p->jobs[i].assignment==j->assignment) origin=&p->jobs[i];
    if (!origin || !same(origin,j) || !valid(origin->deadline_ms,t) ||
        origin->deadline_ms-j->deadline_ms>VALID_MS) return -2;
    if (p->queued || p->used) return 0;
    unsigned slot=0;
    while (slot<GP_PENDING && p->pending[slot].request) ++slot;
    if (slot==GP_PENDING) return 0;
    struct gp_receipt r={.job_id=j->job_id,.request=p->next_id,.height=j->height};
    size_t n=result_json(p->tx,&r,proof);
    if (!n) return fail(p);
    p->pending[slot]=(struct tp_pending){.token=token,.request=p->next_id};
    p->slot=slot;
    p->queued=(unsigned)n;
    p->expires=j->deadline_ms;
    p->write_by=t+WRITE_MS;
    *request=p->next_id++;
    return 1;
}
