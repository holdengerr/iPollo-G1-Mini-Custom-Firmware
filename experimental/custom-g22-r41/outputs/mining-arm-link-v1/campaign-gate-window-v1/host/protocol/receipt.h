#ifndef G1_RECEIPT_H
#define G1_RECEIPT_H
#include "link.h"
#include <string.h>

/* Optional read-only lookup for a result displaced from the fast cache.
 * Return GL_IDLE for no final record, GL_OK for one exact receipt and
 * GL_ERROR for any uncertainty. An on-disk intent is not a final record.
 * Only use with a fresh session and a serialized, non-reentrant owner. */
struct gl_receipt {
    uint32_t session;
    struct gl_seen row;
};
typedef int (*gl_lookup_fn)(void *, uint32_t, uint32_t, struct gl_receipt *);

static inline int gl_recall(const struct gl_frame *f, gl_lookup_fn lookup, void *ctx,
                            enum gl_verdict *verdict)
{
    struct gl_receipt saved = {0};
    if (!f || !f->session || !f->job || !f->id || f->kind != GL_PROOF ||
        !f->data || !verdict || !lookup) return GL_ERROR;
    int rc = lookup(ctx, f->session, f->id, &saved);
    if (rc == GL_IDLE) return GL_IDLE;
    if (rc != GL_OK || saved.session != f->session || saved.row.id != f->id ||
        saved.row.job != f->job || memcmp(saved.row.data, f->data, GL_RESULT) ||
        saved.row.verdict < GL_ADMITTED || saved.row.verdict > GL_DUP)
        return GL_ERROR;
    *verdict = (enum gl_verdict)saved.row.verdict;
    return GL_OK;
}

int gl_receive_with_history(struct gl_host *, const uint8_t *, size_t,
                            gl_admit_fn, void *, uint8_t ack[GL_META],
                            gl_lookup_fn, void *);
#endif
