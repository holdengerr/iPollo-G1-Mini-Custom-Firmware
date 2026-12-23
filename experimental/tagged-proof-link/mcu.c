#include "link.h"

static void inc(struct gl_mcu *m, uint32_t *v)
{
    if (*v != UINT32_MAX) ++*v;
    else m->saturated = 1;
}

static void note(struct gl_mcu *m, enum gl_event e, uint32_t job, uint32_t id)
{
    inc(m, &m->count[e]);
    if (m->trace) m->trace(m->trace_ctx, e, job, id, m->depth);
}

static void release(struct gl_mcu *m, struct gl_slot *s, enum gl_event e)
{
    uint32_t id = s->id;
    s->id = 0;
    --m->depth;
    note(m, e, s->job, id);
}

static int fail(struct gl_mcu *m)
{
    m->failed = 1;
    return GL_ERROR;
}

bool gl_mcu_init(struct gl_mcu *m, uint32_t session, uint32_t retry_ticks)
{
    if (!m || !session || !retry_ticks || retry_ticks > INT32_MAX) return false;
    for (size_t i = 0; i < sizeof *m; ++i) ((uint8_t *)m)[i] = 0;
    m->session = session;
    m->retry_ticks = retry_ticks;
    return true;
}

int gl_apply(struct gl_mcu *m, const uint8_t *in, size_t n, gl_launch_fn launch,
             void *ctx, uint8_t started[GL_META])
{
    if (!m || !m->session || !started || m->failed || !launch) return GL_ERROR;
    struct gl_frame f;
    if (!gl_read(in, n, &f) || f.session != m->session || f.kind != GL_JOB ||
        f.job < m->job || f.id < m->cutoff || !gl_inner(f.data, GL_WORK)) return GL_IDLE;
    if (f.job == m->job) {
        if (f.id != m->cutoff) return GL_IDLE;
        for (unsigned i = 0; i < GL_WORK; ++i)
            if (m->current[i] != f.data[i]) return GL_IDLE;
    } else {
        /* The latest clean cutoff travels with EVERY job even after a dropped
         * clean frame. A launch never waits for delivery of a previous result. */
        for (unsigned i = 0; i < GL_QUEUE; ++i) {
            struct gl_slot *s = &m->queue[i];
            if (s->id && s->job < f.id)
                release(m, s, s->attempts ? GL_CLEAR_SENT : GL_CLEAR_UNSENT);
        }
        if (!launch(ctx, f.data)) return fail(m);
        for (unsigned i = 0; i < GL_WORK; ++i) m->current[i] = f.data[i];
        m->job = f.job;
        m->cutoff = f.id;
        note(m, GL_LAUNCH, m->job, 0);
    }
    gl_write(started, GL_STARTED, 0, m->session, m->job, m->cutoff, NULL);
    return GL_OK;
}

int gl_capture(struct gl_mcu *m, bool ready, gl_collect_fn collect, void *ctx)
{
    if (!m || m->failed || !m->job || !collect) return GL_ERROR;
    inc(m, &m->ready_polls);
    if (!ready) return GL_IDLE;
    note(m, GL_OBSERVED, m->job, 0);
    if (m->last_id == UINT32_MAX) return fail(m);
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        struct gl_slot *s = &m->queue[i];
        if (s->id) continue;
        /* Caller reads all result words and clears READY exactly once. */
        if (!collect(ctx, s->data)) return fail(m);
        note(m, GL_EXTRACT, m->job, m->last_id + 1);
        if (!gl_inner(s->data, GL_RESULT)) return fail(m);
        s->job = m->job;
        s->id = ++m->last_id;
        s->attempts = 0;
        ++m->depth;
        if (m->peak < m->depth) m->peak = m->depth;
        note(m, GL_ENQUEUE, s->job, s->id);
        return GL_OK;
    }
    /* Do not overwrite or clear an uncollected latch on saturation. */
    note(m, GL_BLOCKED, m->job, 0);
    return GL_IDLE;
}

static struct gl_slot *due(struct gl_mcu *m, uint32_t now)
{
    struct gl_slot *pick = NULL;
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        struct gl_slot *s = &m->queue[i];
        if (!s->id) continue;
        if (s->attempts) {
            if ((uint32_t)(now - s->last_tx) < m->retry_ticks) continue;
            if (s->attempts == GL_ATTEMPTS) {
                release(m, s, GL_EXPIRE);
                continue;
            }
        }
        if (!pick || s->id < pick->id) pick = s;
    }
    return pick;
}

static int finish_send(struct gl_mcu *m, struct gl_slot *pick, uint32_t now, enum gl_status rc)
{
    if (rc == GL_IDLE) return GL_IDLE; /* zero bytes written */
    if (rc != GL_OK) return fail(m); /* partial or failed write */
    ++pick->attempts;
    pick->last_tx = now;
    note(m, pick->attempts == 1 ? GL_FIRST : GL_RETRY, pick->job, pick->id);
    return GL_OK;
}

int gl_poll_parts(struct gl_mcu *m, uint32_t now, gl_send_parts_fn send, void *ctx)
{
    if (!m || m->failed || !m->session || !send) return GL_ERROR;
    struct gl_slot *pick = due(m, now);
    if (!pick) return GL_IDLE;
    uint8_t prefix[16], trailer[2];
    gl_proof_parts(prefix, trailer, m->session, pick->job, pick->id, pick->data);
    return finish_send(m, pick, now, send(ctx, prefix, pick->data, trailer));
}

int gl_poll_tx(struct gl_mcu *m, uint32_t now, gl_send_fn send, void *ctx)
{
    if (!m || m->failed || !m->session || !send) return GL_ERROR;
    struct gl_slot *pick = due(m, now);
    if (!pick) return GL_IDLE;
    uint8_t wire[GL_RESULT_SIZE];
    gl_write(wire, GL_PROOF, 0, m->session, pick->job, pick->id, pick->data);
    return finish_send(m, pick, now, send(ctx, wire));
}

int gl_ack(struct gl_mcu *m, const uint8_t *in, size_t n)
{
    if (!m || !m->session || m->failed) return GL_ERROR;
    struct gl_frame f;
    if (!gl_read(in, n, &f) || f.kind != GL_ACK || f.session != m->session)
        return GL_IDLE;
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        struct gl_slot *s = &m->queue[i];
        if (s->job != f.job || s->id != f.id || !s->attempts) continue;
        inc(m, &m->ack[f.verdict]);
        release(m, s, GL_RETIRE);
        return GL_OK;
    }
    note(m, GL_IGNORED, f.job, f.id);
    return GL_IDLE;
}
