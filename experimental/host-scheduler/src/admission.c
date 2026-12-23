#include "admission.h"
#include "stage_d_host_math.h"
#include <string.h>

bool ad_init(struct admission *a, uint32_t session, ad_commit commit, void *sink)
{
    if (!a || !commit || !session) return false;
    memset(a, 0, sizeof *a);
    a->commit = commit;
    a->sink = sink;
    return gl_host_init(&a->link, session);
}

static bool future(uint32_t expiry, uint32_t now)
{
    uint32_t delta = expiry - now;
    return delta && delta <= INT32_MAX;
}

int ad_issue(struct admission *a, const uint8_t work[GL_WORK], uint32_t epoch,
             uint32_t height, uint64_t difficulty, uint32_t expires_ms,
             uint64_t pool, uint64_t assignment, bool clean, uint8_t out[GL_JOB_SIZE])
{
    if (!a || !pool || !assignment || !epoch || !height || !difficulty ||
        !gl_inner(work, GL_WORK) || !future(expires_ms, a->now_ms)
        || epoch < a->epoch || (epoch == a->epoch && height < a->height))
        return GL_ERROR;
    for (unsigned i = 0; i < AD_JOBS; ++i) {
        const struct ad_job *old = &a->jobs[i];
        if (old->epoch != epoch) continue;
        if (old->pool != pool) return GL_ERROR;
        if (old->assignment != assignment) continue;
        if (old->height != height || old->difficulty != difficulty ||
            old->deadline_ms != expires_ms || memcmp(old->work+4,work+4,238))
            return GL_ERROR;
    }
    clean = clean || epoch != a->epoch || height != a->height;
    if (gl_job(&a->link, work, clean, out) != GL_OK) return GL_ERROR;
    a->epoch = epoch;
    a->height = height;
    uint32_t g = a->link.issued;
    struct ad_job *j = &a->jobs[g % AD_JOBS];
    j->session = a->link.session;
    j->id = g;
    j->epoch = epoch;
    j->height = height;
    j->difficulty = difficulty;
    j->pool = pool;
    j->assignment = assignment;
    j->started = false;
    j->deadline_ms = expires_ms;
    memcpy(j->work, work, GL_WORK);
    return GL_OK;
}

int ad_started(struct admission *a, const uint8_t *wire, size_t len)
{
    if (!a) return GL_ERROR;
    int rc = gl_started(&a->link, wire, len);
    if (rc == GL_OK) a->jobs[a->link.started % AD_JOBS].started = true;
    return rc;
}

bool ad_current(const struct admission *a, const struct ad_job *j)
{
    if (!a || !j || !j->id || j->session != a->link.session ||
        j->id < a->link.cutoff || j->id > a->link.issued ||
        j->epoch != a->epoch || j->height != a->height ||
        !future(j->deadline_ms, a->now_ms)) return false;
    const struct ad_job *stored = &a->jobs[j->id % AD_JOBS];
    return stored->id == j->id && stored->difficulty == j->difficulty &&
           stored->pool == j->pool && stored->assignment == j->assignment &&
           stored->started && j->started &&
           stored->deadline_ms == j->deadline_ms && !memcmp(j->work, stored->work, GL_WORK);
}

static enum gl_verdict evaluate(void *ctx, uint32_t session, uint32_t job,
                          uint32_t id, const uint8_t *proof, bool preview)
{
    struct admission *a = ctx;
    if (!a || !id || !gl_inner(proof, GL_RESULT)) return GL_INVALID;
    const struct ad_job *j = &a->jobs[job % AD_JOBS];
    if (session == a->link.session && job && job == j->id && !j->started &&
        job == a->link.issued && future(j->deadline_ms, a->now_ms)) {
        if (!preview) ++a->unconfirmed;
        return GL_BUSY;
    }
    if (session != a->link.session || j->id != job || !ad_current(a, j)) {
        if (!preview) ++a->stale;
        return GL_STALE;
    }
    /* Observation generation is only a hint. Never relabel an old proof as
     * new merely because READY was first observed after a replacement. */
    if (!g1_stage_d_cycle(j->work, proof)) {
        if (!preview) ++a->wrong;
        return GL_INVALID;
    }
    bool shared = false;
    for (unsigned i = 0; i < AD_JOBS; i++) {
        const struct ad_job *other = &a->jobs[i];
        if (other == j || !other->id) continue;
        bool equivalent = other->work[244] == j->work[244] &&
                          !memcmp(other->work+4, j->work+4, 238);
        if (equivalent || g1_stage_d_cycle(other->work, proof)) {
            /* Separate seed refreshes of one immutable pool assignment
             * need no guess about which RUN produced the proof. */
            if (other->pool == j->pool && other->epoch == j->epoch &&
                other->assignment == j->assignment && ad_current(a,other)) {
                shared = true;
                continue;
            }
            if (!preview) ++a->ambiguous;
            return GL_INVALID;
        }
    }
    if (preview) return GL_ADMITTED;
    enum gl_verdict v = a->commit(a->sink, j, id, proof);
    if (v == GL_ADMITTED) {
        ++a->queued;
        if (shared) ++a->same_assignment;
    }
    return v;
}

enum gl_verdict ad_verify(void *ctx, uint32_t session, uint32_t job,
                          uint32_t id, const uint8_t *proof)
{
    return evaluate(ctx,session,job,id,proof,false);
}

bool ad_preview(struct admission *a,uint32_t session,uint32_t job,
                uint32_t id,const uint8_t *proof)
{
    return evaluate(a,session,job,id,proof,true)==GL_ADMITTED;
}
