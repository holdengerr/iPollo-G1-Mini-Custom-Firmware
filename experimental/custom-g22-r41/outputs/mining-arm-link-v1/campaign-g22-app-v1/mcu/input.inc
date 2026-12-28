/* All queue changes and UART writes belong to this foreground. */
static bool stall_tx(struct runtime_state *s)
{
    return ++s->engine.blocked_tx < RX_GAP_TURNS || stop_runtime(s,STOP_TX);
}

static bool accept_ack(struct runtime_state *s, const uint8_t *p, const struct gl_frame *f)
{
    struct engine *e=&s->engine;
    struct tx_owner *x=&s->tx;
    if (x->next && x->slot>=GL_QUEUE) return stop_runtime(s,STOP_LINK);
    if (x->next && f->job==x->job && f->id==x->id && e->link.queue[x->slot].attempts) {
        /* A previous-attempt ACK can arrive halfway through a retry. Keep
         * the payload immutable until the last byte has been handed off. */
        if (x->deferred && x->deferred!=f->verdict) return stop_runtime(s,STOP_LINK);
        x->deferred=f->verdict;
        return true;
    }
    e->verdict=f->verdict;
    if (gl_ack(&e->link,p,GL_META)==GL_OK) e->latest_host=e->turn;
    return true;
}

/* Strict receiver. A damaged stream cannot be resynchronized in this
 * session. e->rx.used includes partial ACKs so the inherited RX lease and
 * observer backoff cover both paths. */
static bool incoming(struct runtime_state *s,uint8_t byte)
{
    struct engine *e=&s->engine;
    struct tx_owner *x=&s->tx;
    struct gl_stream *r=&e->rx;
    unsigned i=r->used;
    if (i>=GL_JOB_SIZE || (!i && byte!=0xc3) || (i==1 && byte!=0x71) ||
        (i==2 && byte!=TQ_KIND && byte!=GL_ACK && byte!=GL_JOB)) return stop_runtime(s,STOP_RX);
    if (!i) {
        /* An ACK cannot be legitimate if it began before this result's
         * first complete handoff, even if its tail arrives much later. */
        x->ack_ceiling=x->last_first;
        x->began_pending=x->waiting || x->kind==TX_STARTED;
    }
    if (i<3) x->meta[i]=byte;
    if (i==2 && byte==GL_JOB) {
        if (x->waiting || x->began_pending) return stop_runtime(s,STOP_LINK);
        for (unsigned j=0;j<3;++j) r->bytes[j]=x->meta[j];
    }
    r->used=(uint16_t)(i+1);
    if (i<3) return true;
    bool work=x->meta[2]==GL_JOB;
    uint8_t *p=work ? r->bytes : x->meta;
    unsigned n=work ? GL_JOB_SIZE : GL_META;
    if (i>=n) return stop_runtime(s,STOP_RX);
    p[i]=byte;
    if (r->used<n) return true;
    r->used=0;
    struct gl_frame f;
    if (p[2]==TQ_KIND)
        return tq_request(&s->query,e->link.session,p) || stop_runtime(s,STOP_RX);
    if (!gl_read(p,n,&f)) return stop_runtime(s,STOP_RX);
    if (f.session!=e->link.session) return true;
    if (!work) {
        if (f.id>x->ack_ceiling) return stop_runtime(s,STOP_LINK);
        return accept_ack(s,p,&f);
    }
    if (f.job<e->link.job || f.id<e->link.cutoff || !gl_inner(f.data,GL_WORK)) return true;
    x->work=f;
    x->waiting=true;
    x->waiting_since=e->turn;
    return true;
}

/* A named service boundary makes receive polls distinguishable from all
 * TX_READY checks in the linked instruction model. */
__attribute__((noinline))
static bool service_rx(struct runtime_state *s,unsigned limit)
{
    for (unsigned i=0;i<limit && (read32(UART_STATUS)&RX_READY);++i) {
        s->engine.latest_byte=s->engine.turn;
        if (!incoming(s,(uint8_t)read32(FIFO))) return false;
    }
    return true;
}
