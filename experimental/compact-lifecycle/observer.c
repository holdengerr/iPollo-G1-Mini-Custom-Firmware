#include "observer.h"

static void fail(struct ll *s,unsigned why)
{
    if (!s->fault) s->fault=(uint8_t)why;
}

void ll_gap(struct ll *s) { fail(s,CG_GAP); }

static void reset(struct ll *s,uint32_t generation,uint32_t serial)
{
    for (unsigned i=0;i<sizeof *s;++i) ((unsigned char *)s)[i]=0;
    s->generation=generation;
    s->serial=serial;
    if (generation==LL_UNKNOWN || serial==UINT32_MAX) fail(s,CG_EXHAUSTED);
}

void ll_init(struct ll *s,uint32_t generation) { reset(s,generation,0); }

static unsigned head(const struct ll *s)
{
    return (s->ack_sent+s->ack_unsent)&63u;
}

void ll_check(struct ll *s,unsigned depth,unsigned producer,unsigned consumer)
{
    if (depth!=s->pending || producer!=(s->enqueued&63u) || consumer!=head(s))
        fail(s,CG_INDEX);
}

void ll_poll(struct ll *s,int ready)
{
    if (s->fault) return;
    if (s->tx || s->staged) { fail(s,CG_ORDER); return; }
    if (s->polls==UINT32_MAX || (ready && s->positive==UINT16_MAX)) {
        fail(s,CG_EXHAUSTED); return;
    }
    ++s->polls;
    s->ready=!!ready;
    s->positive+=s->ready;
    /* A further copy at full depth can overwrite the oldest result. */
    if (s->ready && s->pending==LL_CAPACITY) fail(s,CG_FULL);
}

void ll_extract(struct ll *s,uint32_t origin)
{
    if (s->fault) return;
    if (!s->ready || s->tx || s->staged) { fail(s,CG_ORDER); return; }
    s->ready=0;
    s->staged=1;
    ++s->extracted;
    if (origin==LL_UNKNOWN) ++s->origin_unknown;
    else if (origin!=s->generation) ++s->origin_other;
}

int ll_enqueue(struct ll *s,unsigned slot)
{
    if (!s->staged || s->tx || s->pending==LL_CAPACITY) fail(s,CG_ORDER);
    if (slot!=(s->enqueued&63u)) fail(s,CG_INDEX);
    if (s->fault) return 0;
    s->staged=0;
    ++s->enqueued;
    if (++s->pending>s->peak) s->peak=s->pending;
    return 1;
}

void ll_tx_start(struct ll *s,unsigned slot)
{
    if (!s->pending || s->staged || s->tx || slot!=head(s)) fail(s,CG_ORDER);
    if (!s->fault) s->tx=1;
}

void ll_tx_done(struct ll *s,unsigned slot)
{
    if (!s->tx || slot!=head(s)) fail(s,CG_ORDER);
    if (s->fault) return;
    s->tx=0;
    if (s->first_tx==s->ack_sent) ++s->first_tx;
    else if (s->retries==UINT16_MAX) fail(s,CG_EXHAUSTED);
    else ++s->retries;
}

void ll_retire(struct ll *s,unsigned slot)
{
    if (s->tx || s->staged || !s->pending || slot!=head(s)) fail(s,CG_ORDER);
    if (s->fault) return;
    if (s->first_tx==s->ack_sent) ++s->ack_unsent;
    else ++s->ack_sent;
    --s->pending;
}

void ll_snapshot(struct ll *s,struct ll *out)
{
    if (s->tx || s->staged) fail(s,CG_GAP);
    if (s->serial==UINT32_MAX) fail(s,CG_EXHAUSTED);
    else ++s->serial;
    for (unsigned i=0;i<sizeof *s;++i)
        ((unsigned char *)out)[i]=((const unsigned char *)s)[i];
}

/* Only after an actual complete reset. The caller owns a disjoint output
 * slot and must account for any overwrite before a consumer gets a copy. */
void ll_close(struct ll *s,unsigned reason,struct ll *out)
{
    if (reason<LL_WORK || reason>LL_MODE || out==s) { fail(s,CG_ORDER); return; }
    ll_snapshot(s,out);
    if (!out->fault) {
        out->clear_sent=out->first_tx-out->ack_sent;
        out->clear_unsent=out->pending-out->clear_sent;
        out->pending=0;
    }
    out->closed=1;
    out->reset_reason=reason;
    uint32_t g=s->generation;
    if (reason==LL_WORK && g!=LL_UNKNOWN) ++g;
    reset(s,g,s->serial);
}
