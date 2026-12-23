#include "scheduler.h"
#include <string.h>

bool sc_init(struct scheduler *s, struct native_host *host, uint32_t validity,
             uint32_t refresh)
{
    if (!s || !host || host->failed || !validity || validity>INT32_MAX ||
        (refresh && refresh>=validity)) return false;
    *s=(struct scheduler){.host=host,.validity_ms=validity,.refresh_ms=refresh};
    return true;
}

bool sc_begin(struct scheduler *s, uint64_t id)
{
    if (!s || !s->host || s->host->failed || s->host->pool.pool ||
        !id || id<=s->connection) return false;
    /* An uncertain socket write can disconnect below the scheduler. */
    sc_end(s);
    if (!gp_connect(&s->host->pool,id)) return false;
    s->connection=id;
    return true;
}

void sc_end(struct scheduler *s)
{
    if (!s || !s->host) return;
    gp_disconnect(&s->host->pool);
    memset(&s->current,0,sizeof s->current);
    s->has_notification=s->authenticated=s->template_pending=false;
    s->waiting_job=false;
    s->issued_ms=s->end_ms=0;
}

static enum schedule_action disconnect_bad(struct scheduler *s)
{
    sc_end(s);
    return SC_ERROR;
}

static bool same_template(const struct gp_job *a, const struct gp_job *b)
{
    return a->height==b->height && a->job_id==b->job_id &&
           a->difficulty==b->difficulty && !memcmp(a->header,b->header,sizeof a->header);
}

static enum schedule_action issue(struct scheduler *s, uint64_t now,
                                  const uint8_t *seed, uint8_t *job)
{
    if (!seed || !job || now>=s->end_ms) return disconnect_bad(s);
    if (seed!=s->current.seed) memcpy(s->current.seed,seed,8);
    /* All changes to eligibility already took effect on receipt. A zero
     * height in admission makes the next gp_issue advance the wire cutoff. */
    if (!nh_job(s->host,&s->current,false,now,job)) return disconnect_bad(s);
    s->issued_ms=now;
    s->waiting_job=false;
    return SC_ISSUE;
}

enum schedule_action sc_timer(struct scheduler *s, uint64_t now, const uint8_t seed[8],
                              uint8_t job[GL_JOB_SIZE])
{
    if (!s || !s->host || !nh_read(s->host,NULL,0,now)) return disconnect_bad(s);
    if (!s->host->pool.pool || !s->authenticated || !s->current.assignment) return SC_WAIT;
    if (now>=s->end_ms) return disconnect_bad(s);
    /* Dispatch owns the independent START deadline across reconnect. */
    if (s->host->host.link.started!=s->host->host.link.issued) return SC_WAIT;
    if (s->waiting_job) return issue(s,now,s->current.seed,job);
    if (!s->refresh_ms || now-s->issued_ms<s->refresh_ms) return SC_WAIT;
    return issue(s,now,seed,job);
}

enum schedule_action sc_line(struct scheduler *s, uint64_t source,
                             const char *line, size_t n, uint64_t now,
                             const uint8_t seed[8], uint8_t job[GL_JOB_SIZE])
{
    (void)job;
    if (!s || !s->host) return SC_ERROR;
    struct gp_pool *p=&s->host->pool;
    if (!p->pool || source!=p->pool) return SC_OLD_CONNECTION;
    if (!nh_read(s->host,NULL,0,now)) return disconnect_bad(s);
    struct gpp_message m;
    if (!gpp_parse(line,n,&m)) return disconnect_bad(s);
    if (!s->authenticated) {
        if (m.kind!=GPP_LOGIN) return disconnect_bad(s);
        s->authenticated=s->template_pending=true;
        return SC_REQUEST_TEMPLATE;
    }
    switch (m.kind) {
    case GPP_TEMPLATE:
        if (!s->template_pending) return disconnect_bad(s);
        s->template_pending=false;
        /* An unsolicited job overtook the initial request. */
        if (s->has_notification) return SC_OLD_TEMPLATE;
        break;
    case GPP_JOB:
        s->has_notification=true;
        break;
    case GPP_ACCEPT:
    case GPP_REJECT:
    case GPP_STALE:
        if (!gp_reply(p,source,m.id,strlen(m.id),
                      m.kind==GPP_ACCEPT?GP_ACCEPT:GP_REJECT,&s->last))
            return disconnect_bad(s);
        if (m.kind==GPP_STALE) ++s->stale;
        return SC_RECEIPT;
    default:
        return disconnect_bad(s);
    }
    if (s->current.assignment && m.job.height<s->current.height)
        return disconnect_bad(s);
    if (s->current.assignment && m.job.job_id && m.clean_present &&
        !m.clean && same_template(&s->current,&m.job))
        return now<s->end_ms?SC_DUP_NOTIFICATION:disconnect_bad(s);
    /* Missing replacement semantics revoke prior assignments. Explicit
     * non-clean jobs retain previous eligibility only at the same height. */
    bool clean=!m.job.job_id || !m.clean_present || m.clean || m.job.height!=s->current.height;
    /* A conflicting re-use of a pool ID is ambiguous even if the sender
     * requested retention. Include older live entries and the unsent one. */
    if (s->current.assignment && s->current.job_id==m.job.job_id) clean=true;
    for (unsigned i=0; !clean && i<AD_JOBS; ++i) {
        const struct ad_job *old=&p->host->jobs[i];
        if (old->id && old->epoch==p->host->epoch && p->job_ids[i]==m.job.job_id)
            clean=true;
    }
    if (!seed || s->next_assignment==UINT64_MAX || now>UINT64_MAX-s->validity_ms ||
        (clean && !gp_clean(p)))
        return disconnect_bad(s);
    s->end_ms=now+s->validity_ms;
    s->current=m.job;
    s->current.assignment=++s->next_assignment;
    s->current.pool=source;
    s->current.deadline_ms=(uint32_t)s->end_ms;
    memcpy(s->current.seed,seed,8);
    s->waiting_job=true;
    return SC_QUEUED;
}
