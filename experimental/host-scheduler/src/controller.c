#include "controller.h"
#include "receipt.h"
int nh_lookup(void *, uint32_t, uint32_t, struct gl_receipt *);
#include <string.h>
_Static_assert((int)OBS_BYTES==(int)RX_PAGE, "wire page length");

static void latch_failure(struct native_host *h)
{
    h->failed=true;
    gp_disconnect(&h->pool);
}

static bool on_frame(void *owner, enum rx_kind kind, const uint8_t *p, size_t n)
{
    struct native_host *h=owner;
    if (kind==RX_TRACE) {
        struct obs_report report;
        int rc=obs_read(&h->monitor,p,(unsigned)n,&report);
        return rc==1 && h->record(h->ctx,&report);
    }
    if (kind==RX_START) {
        struct gl_frame f;
        if (!gl_read(p,n,&f)) return false;
        /* A launch already superseded while in flight has no usable binding
         * unless it was still current at confirmation. */
        if (f.job<h->host.link.issued) return f.job<h->host.link.cutoff;
        return ad_started(&h->host,p,n)==GL_OK;
    }
    if (kind!=RX_RESULT) return true;
    for (unsigned i=0;i<h->count;++i) {
        uint8_t *old=h->pending[(h->head+i)%GL_QUEUE];
        if (memcmp(old+12,p+12,4)) continue; /* per-session proof ID */
        if (memcmp(old,p,n)) return false;
        ++h->repeated;
        return true;
    }
    if (h->count==GL_QUEUE) {
        /* A cancelled in-flight job may leave stale bytes queued locally.
         * Withhold this ACK until retransmission. Never overwrite a result. */
        ++h->deferred;
        return true;
    }
    memcpy(h->pending[(h->head+h->count)%GL_QUEUE],p,n);
    if (++h->count>h->peak) h->peak=h->count;
    return true;
}

bool nh_open(struct native_host *h, struct pl_ledger *ledger, uint32_t session,
             uint64_t now, uint64_t gap, bool (*record)(void *,const struct obs_report *), void *ctx)
{
    if (!h || !record || pl_failed(ledger)) return false;
    memset(h,0,sizeof *h);
    h->ledger=ledger;
    h->first_row=pl_count(ledger);
    h->monitor.session=session;
    h->record=record;
    h->ctx=ctx;
    h->failed=!(ad_init(&h->host,session,pl_commit,ledger) &&
                gp_init(&h->pool,&h->host,ledger) &&
                rx_init(&h->serial,session,now,gap,on_frame,h));
    return !h->failed;
}

bool nh_arm(struct native_host *h, uint32_t witness, uint64_t now, uint64_t end,
            uint32_t max_jobs, uint32_t budget)
{
    if (!h || h->failed) return false;
    if (h->armed || !h->serial.a4 || witness!=UINT32_C(0x4dc10001) ||
        !max_jobs || max_jobs>AD_JOBS || !budget || now>=end ||
        end-now>INT32_MAX || !rx_tick(&h->serial,now)) {
        latch_failure(h);
        return false;
    }
    h->armed=true;
    h->armed_ms=h->safety_ms=now;
    h->sample_budget_ms=budget;
    h->end_ms=end;
    h->max_jobs=max_jobs;
    return true;
}

bool nh_health(struct native_host *h, uint64_t now, uint64_t request,
               uint64_t reply, uint64_t tach, const uint32_t rpm[4],
               uint32_t mv, bool control_ok)
{
    if (!nh_read(h,NULL,0,now)) return false;
    if (!h->armed || !control_ok || !rpm || (mv!=1059 && mv!=1060) ||
        request<=h->armed_ms || reply<request || reply>now || tach>now ||
        tach<=h->armed_ms || now-request>=h->sample_budget_ms ||
        now-tach>=h->sample_budget_ms) latch_failure(h);
    if (rpm)
        for (unsigned i=0;i<4;++i) if (rpm[i]<1000) latch_failure(h);
    if (h->failed) return false;
    h->checked=true;
    h->safety_ms=tach<request?tach:request;
    return true;
}

bool nh_read(struct native_host *h, const uint8_t *bytes, size_t n, uint64_t now)
{
    if (!h || h->failed) return false;
    if ((!bytes && n) || !rx_tick(&h->serial,now)) latch_failure(h);
    if (h->armed && (now>=h->end_ms || now-h->safety_ms>=h->sample_budget_ms))
        latch_failure(h);
    for (size_t i=0;i<n && !h->failed;++i)
        if (!rx_byte(&h->serial,bytes[i],now)) latch_failure(h);
    return !h->failed;
}

bool nh_job(struct native_host *h, const struct gp_job *j, bool clean,
            uint64_t now, uint8_t wire[GL_JOB_SIZE])
{
    if (!nh_read(h,NULL,0,now) || !h->serial.a4 || !h->checked) return false;
    if (h->host.link.issued>=h->max_jobs) {
        latch_failure(h);
        return false;
    }
    if (!gp_issue(&h->pool,j,(uint32_t)now,clean,wire)) return false;
    if (!rx_issue(&h->serial,wire,now)) latch_failure(h);
    return !h->failed;
}

int nh_process(struct native_host *h, uint64_t now, uint8_t ack[GL_META])
{
    if (!ack || !nh_read(h,NULL,0,now)) return GL_ERROR;
    if (!h->count) return GL_IDLE;
    /* Keep the same head until the worker confirms persistence. Re-run
     * admission against the current cutoff before releasing any ACK. */
    unsigned released=pl_count(h->ledger);
    /* A parked head need not wait for its successor. A reported
     * storage error must still stop the controller before release. */
    int saved=pl_collect(h->ledger);
    if (saved==GL_IDLE && !pl_parked(h->ledger)) return GL_IDLE;
    if (saved==GL_ERROR) { latch_failure(h); return GL_ERROR; }
    h->host.now_ms=(uint32_t)now;
    int rc=gl_receive_with_history(&h->host.link,h->pending[h->head],GL_RESULT_SIZE,
                      ad_verify,&h->host,ack,nh_lookup,h);
    if (pl_failed(h->ledger) || rc==GL_ERROR) {
        latch_failure(h);
        return GL_ERROR;
    }
    if (rc==GL_OK) {
        /* A clean job, expiry or ambiguous result can bypass the commit
         * callback after persistence. Never offer that row to the pool. */
        /* A successful head commit may leave its successor completed.
         * Only revoke when this head did not release its own row. */
        if (pl_count(h->ledger)==released) pl_revoke(h->ledger);
        h->head=(h->head+1)%GL_QUEUE;
        --h->count;
    }
    return rc;
}
