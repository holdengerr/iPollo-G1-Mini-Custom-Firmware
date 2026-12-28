#include "pool.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

bool gp_init(struct gp_pool *p, struct admission *a, const struct pl_ledger *l)
{
    if (!p || !a || !a->link.session || a->link.issued || pl_failed(l)) return false;
    /* Restart cannot infer whether any prior receipt reached the pool. */
    *p=(struct gp_pool){.host=a, .ledger=l, .cursor=pl_count(l), .next_id=1000};
    return true;
}

bool gp_clean(struct gp_pool *p)
{
    if (!p || !p->pool) return false;
    p->host->height=0; /* revoke even in the interval before a new job */
    if (p->host->epoch==UINT32_MAX) return false;
    ++p->host->epoch;
    return true;
}

bool gp_connect(struct gp_pool *p, uint64_t pool)
{
    if (!p || !p->host || p->pool || !pool || pool==p->last_pool ||
        p->host->epoch==UINT32_MAX || pl_failed(p->ledger)) return false;
    p->pool=pool;
    return gp_clean(p);
}

void gp_disconnect(struct gp_pool *p)
{
    if (!p || !p->pool) return;
    p->last_pool=p->pool;
    p->pool=0;
    p->host->height=0;
    for (unsigned i=0;i<GP_PENDING;i++) {
        if (p->pending[i].request && p->pending[i].request!=p->unwritten_request)
            ++p->unknown;
        p->pending[i].request=0;
    }
}

/* Port of continuous-host/hour-rail-pool-integrity-v1 work_frame().
 * Preserve the stock lane-one seed transformation and fixed trailer. */
bool gp_issue(struct gp_pool *p, const struct gp_job *j, uint32_t now,
              bool clean, uint8_t wire[GL_JOB_SIZE])
{
    if (!p || !p->pool || !j || j->pool!=p->pool || pl_failed(p->ledger)) return false;
    struct admission *a=p->host;
    a->now_ms=now;
    if ((clean || (a->height && j->height>a->height)) && !gp_clean(p)) return false;
    if (!wire || !j->assignment || !j->height || !j->difficulty ||
        j->difficulty>UINT32_MAX || j->height<a->height) return false;
    uint8_t work[GL_WORK]={0xff,0x55};
    memcpy(work+4,j->header,238);
    memcpy(work+242,j->seed,8);
    work[244]=(work[244]&0xcfu)|0x10u;
    work[245]=0;
    work[257]=1;
    uint16_t c=gl_crc(work+2,GL_WORK-4);
    work[258]=c>>8;
    work[259]=c;
    for (unsigned i=0;i<AD_JOBS;i++) {
        const struct ad_job *old=&a->jobs[i];
        if (!old->id) continue;
        if (!memcmp(old->work+242,work+242,8)) return false;
        if (old->epoch!=a->epoch) continue;
        if (old->assignment==j->assignment && p->job_ids[i]!=j->job_id) return false;
        if (p->job_ids[i]==j->job_id && old->assignment!=j->assignment) return false;
    }
    if (ad_issue(a,work,a->epoch,j->height,j->difficulty,j->deadline_ms,
                 p->pool,j->assignment,!a->height,wire)!=GL_OK) return false;
    p->job_ids[a->link.issued%AD_JOBS]=j->job_id;
    p->generations[a->link.issued%AD_JOBS]=a->link.issued;
    return true;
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

enum gp_action gp_send_next(struct gp_pool *p, gp_clock clock_ms, gp_write emit, void *ctx)
{
    if (!p || !p->pool || !clock_ms || !emit || !p->next_id ||
        pl_failed(p->ledger)) return GP_ERROR;
    if (p->cursor==pl_count(p->ledger)) return GP_IDLE;
    struct pl_record row;
    if (!pl_get(p->ledger,p->cursor,&row)) return GP_ERROR;
    const struct ad_job *j=&row.job;
    unsigned slot=0;
    while (slot<GP_PENDING && p->pending[slot].request) ++slot;
    if (slot==GP_PENDING) return GP_FULL;
    struct gp_receipt r={.pool=j->pool,.assignment=j->assignment,
        .job_id=p->job_ids[j->id%AD_JOBS],.difficulty=j->difficulty,
        .epoch=j->epoch,.session=j->session,.job=j->id,.proof=row.proof_id,
        .height=j->height,.request=p->next_id};
    char line[GP_LINE];
    size_t n=result_json(line,&r,row.proof);
    if (!n) return GP_ERROR;
    /* Time and binding check immediately before the one outbound operation. */
    r.sent_ms=p->host->now_ms=clock_ms(ctx);
    /* Keep the row outstanding through the final gate. This also keeps
     * the original write deadline visible to every nested clock check. */
    if (p->wait_request) return GP_ERROR;
    if (row.release!=PL_READY || row.verdict!=GL_ADMITTED || j->pool!=p->pool ||
        p->generations[j->id%AD_JOBS]!=j->id || !ad_current(p->host,j)) {
        ++p->cursor;
        return GP_SUPPRESSED;
    }
    ++p->next_id;
    p->pending[slot]=r;
    bool sent=emit(ctx,&r,line,n);
    uint32_t wait=p->wait_request;
    p->wait_request=0;
    if (!sent && wait==r.request && p->pool==r.pool &&
        p->pending[slot].request==r.request) {
        /* No send was attempted. Retire this unused ID. Consider the
         * original ledger row afresh after the input has been parsed. */
        p->pending[slot]=(struct gp_receipt){0};
        return GP_DEFER;
    }
    ++p->cursor;
    if (sent && !wait) return GP_SENT;
    gp_disconnect(p);
    return GP_UNKNOWN;
}

bool gp_reply(struct gp_pool *p, uint64_t pool, const char *id, size_t length,
              enum gp_result result, struct gp_receipt *out)
{
    if (!p || !pool || p->pool!=pool || !id || !length || length>10 || !out ||
        (result!=GP_ACCEPT && result!=GP_REJECT && result!=GP_UNCERTAIN)) return false;
    for (unsigned i=0;i<GP_PENDING;i++) {
        struct gp_receipt *r=&p->pending[i];
        if (!r->request) continue;
        char want[11];
        if (snprintf(want,sizeof want,"%" PRIu32,r->request)!=(int)length ||
            memcmp(want,id,length)) continue;
        *out=*r;
        r->request=0;
        if (result==GP_ACCEPT) {
            ++p->accepted;
            p->accepted_work+=out->difficulty; /* PL_MAX rows, at most UINT32_MAX each */
        } else if (result==GP_REJECT) ++p->rejected;
        else ++p->unknown;
        return true;
    }
    return false;
}
