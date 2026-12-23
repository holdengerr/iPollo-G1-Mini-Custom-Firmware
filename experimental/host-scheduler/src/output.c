#include "bound.h"
#include <string.h>

static bool halt(struct output *o)
{
    if (o && o->host) {
        o->host->failed=true;
        gp_disconnect(&o->host->pool);
    }
    return false;
}

static bool gate(struct output *o)
{
    if (!o || !o->host || !o->clock || !o->permitted || !o->emit) return halt(o);
    struct native_host *h=o->host;
    if (h->failed || !h->armed || !h->checked || !h->pool.pool ||
        pl_failed(h->ledger) || !o->permitted(o->ctx)) return halt(o);
    uint64_t t=o->clock(o->ctx);
    if (!nh_read(h,NULL,0,t)) return halt(o);
    h->host.now_ms=(uint32_t)t;
    return true;
}

bool out_job(struct output *o, const uint8_t wire[GL_JOB_SIZE])
{
    struct gl_frame f;
    if (!o || !o->host || !gl_read(wire,GL_JOB_SIZE,&f) || f.kind!=GL_JOB)
        return halt(o);
    struct admission *a=&o->host->host;
    const struct ad_job *j=&a->jobs[f.job%AD_JOBS];
    if (f.session!=a->link.session || f.job!=a->link.issued || j->id!=f.job ||
        f.id!=a->link.cutoff || j->epoch!=a->epoch || j->height!=a->height ||
        j->pool!=o->host->pool.pool || j->started || memcmp(f.data,j->work,GL_WORK))
        return halt(o);
    if (!gate(o)) return false;
    uint32_t remaining=j->deadline_ms-a->now_ms;
    if (!remaining || remaining>INT32_MAX ||
        !o->emit(o->ctx,OUT_JOB,wire,GL_JOB_SIZE)) return halt(o);
    return true;
}

int out_result(struct output *o)
{
    if (!gate(o)) return GL_ERROR;
    uint8_t ack[GL_META];
    int rc=nh_process(o->host,o->host->serial.now,ack);
    if (rc==GL_IDLE) return rc;
    if (rc!=GL_OK || !gate(o) || !o->emit(o->ctx,OUT_ACK,ack,sizeof ack)) {
        halt(o);
        return GL_ERROR;
    }
    return GL_OK;
}

static uint32_t now(void *ctx)
{
    struct output *o=ctx;
    return (uint32_t)o->clock(o->ctx);
}

static bool submit(void *ctx,const struct gp_receipt *r,const char *line,size_t n)
{
    struct output *o=ctx;
    struct admission *a=&o->host->host;
    const struct ad_job *j=&a->jobs[r->job%AD_JOBS];
    const struct nr_submit bound={*r,*j,line,n};
    if (!gate(o) || bound.job.id!=r->job || bound.job.pool!=r->pool ||
        bound.job.assignment!=r->assignment || !ad_current(a,&bound.job)) return halt(o);
    return o->emit(o->ctx,OUT_SUBMIT,&bound,sizeof bound);
}

enum gp_action out_submit(struct output *o)
{
    if (!gate(o)) return GP_ERROR;
    enum gp_action rc=gp_send_next(&o->host->pool,now,submit,o);
    if (rc==GP_ERROR || rc==GP_UNKNOWN) halt(o);
    return rc;
}
