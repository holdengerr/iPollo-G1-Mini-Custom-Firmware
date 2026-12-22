#include "receipt.h"
#include <string.h>

bool gl_host_init(struct gl_host *h, uint32_t session)
{
    if (!h || !session) return false;
    memset(h, 0, sizeof *h);
    h->session = session;
    return true;
}

int gl_job(struct gl_host *h, const uint8_t work[GL_WORK], bool clean,
           uint8_t out[GL_JOB_SIZE])
{
    if (!h || !h->session || !out || h->issued == UINT32_MAX ||
        !gl_inner(work, GL_WORK)) return GL_ERROR;
    ++h->issued;
    if (clean || !h->cutoff) h->cutoff = h->issued;
    for (unsigned i = 0; i < GL_QUEUE; ++i)
        if (h->pending[i].job < h->cutoff) h->pending[i].id = 0;
    gl_write(out, GL_JOB, 0, h->session, h->issued, h->cutoff, work);
    return GL_OK;
}

int gl_started(struct gl_host *h, const uint8_t *in, size_t n)
{
    struct gl_frame f;
    if (!h || !h->session) return GL_ERROR;
    if (!gl_read(in, n, &f) || f.kind != GL_STARTED || f.session != h->session ||
        f.job != h->issued || f.id != h->cutoff) return GL_IDLE;
    h->started = f.job;
    return GL_OK;
}

static bool same_proof(const struct gl_host *h, const struct gl_frame *f)
{
    /* Compare the two result words and 42 proof words, excluding telemetry. */
    for (unsigned i = 0; i < GL_HISTORY + GL_QUEUE; ++i) {
        const struct gl_seen *s = i < GL_HISTORY ? &h->seen[i] : &h->late[i - GL_HISTORY];
        if (s->job == f->job && s->verdict == GL_ADMITTED &&
            !memcmp(s->data + 4, f->data + 4, 176)) return true;
    }
    return false;
}

int gl_receive_with_history(struct gl_host *h, const uint8_t *in, size_t n,
                            gl_admit_fn admit, void *ctx, uint8_t ack[GL_META],
                            gl_lookup_fn lookup, void *archive)
{
    struct gl_frame f;
    if (!h || !h->session || !ack || !admit) return GL_ERROR;
    if (!gl_read(in, n, &f) || f.kind != GL_PROOF || f.session != h->session ||
        f.job > h->issued || !gl_inner(f.data, GL_RESULT)) return GL_IDLE;

    struct gl_seen *s = &h->seen[f.id % GL_HISTORY];
    struct gl_seen *pending = NULL, *empty = NULL;
    for (unsigned i = 0; i < GL_QUEUE; ++i) {
        struct gl_seen *p = &h->pending[i];
        if (h->late[i].id == f.id) s = &h->late[i];
        if (!p->id) empty = p;
        if (p->id != f.id) continue;
        if (p->job != f.job || memcmp(p->data, f.data, GL_RESULT)) return GL_ERROR;
        pending = p;
    }
    enum gl_verdict verdict;
    if (s->id == f.id) {
        /* A reused ID with a changed payload indicates a broken session. */
        if (s->job != f.job || memcmp(s->data, f.data, GL_RESULT)) return GL_ERROR;
        verdict = (enum gl_verdict)s->verdict;
    } else if (!pending && h->high_id >= f.id && h->high_id - f.id >= GL_HISTORY) {
        /* Only a matching final receipt may replace the stale fallback. */
        verdict = GL_STALE;
        if (lookup && gl_recall(&f, lookup, archive, &verdict) == GL_ERROR)
            return GL_ERROR;
    } else {
        if (f.job < h->cutoff) verdict = GL_STALE;
        else if (same_proof(h, &f)) verdict = GL_DUP;
        else verdict = admit(ctx, f.session, f.job, f.id, f.data);
        if (verdict == GL_BUSY) {
            if (!pending) {
                if (!empty) return GL_ERROR;
                empty->id = f.id;
                empty->job = f.job;
                memcpy(empty->data, f.data, GL_RESULT);
            }
            return GL_IDLE;
        }
        if (verdict < GL_ADMITTED || verdict > GL_DUP) return GL_ERROR;
        if (pending) pending->id = 0;
        if (s->id > f.id) {
            s = &h->late[h->next_late];
            h->next_late = (h->next_late + 1) % GL_QUEUE;
        }
        memcpy(s->data, f.data, GL_RESULT);
        s->job = f.job;
        s->id = f.id;
        s->verdict = (uint8_t)verdict;
        if (f.id > h->high_id) h->high_id = f.id;
    }
    gl_write(ack, GL_ACK, (uint8_t)verdict, h->session, f.job, f.id, NULL);
    return GL_OK;
}

int gl_receive(struct gl_host *h, const uint8_t *in, size_t n,
               gl_admit_fn admit, void *ctx, uint8_t ack[GL_META])
{
    return gl_receive_with_history(h, in, n, admit, ctx, ack, NULL, NULL);
}
