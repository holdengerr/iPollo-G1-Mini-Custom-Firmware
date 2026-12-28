/* Existing RX owns its one checked JOB. Revalidate that same buffer after
 * waiting for a grant or completing a status in a later turn. */
static bool still_valid(struct runtime_state *s)
{
    struct gl_frame f;
    struct tx_owner *x=&s->tx;
    struct engine *e=&s->engine;
    if (!gl_read(e->rx.bytes,GL_JOB_SIZE,&f) || f.kind!=GL_JOB ||
        f.session!=e->link.session || f.job!=x->work.job ||
        f.id!=x->work.id || f.data!=x->work.data || !gl_inner(f.data,GL_WORK))
        return stop_runtime(s,STOP_LINK);
    return true;
}

static bool control_grant(struct runtime_state *s,bool *granted)
{
    struct engine *e=&s->engine;
    struct tx_owner *x=&s->tx;
    if (x->kind && x->kind!=TX_STATUS) {
        *granted=true;
        flush_side(s);
        return true;
    }
    if (!x->waiting || x->next) return true;
    bool partial=x->kind==TX_STATUS;
    if (!partial) {
        if (!(read32(UART_STATUS)&TX_READY)) {
            *granted=true;
            return stall_tx(s);
        }
        if (x->waiting_since!=e->turn && !still_valid(s)) return false;
    }
    if (!partial && !service_rx(s,1)) return false;
    uint32_t job=x->work.job;
    bool fresh=job>e->link.job;
    if (fresh) {
        if (!launch_permit(s)) return false;
        if (!partial) {
            /* A full non-clean latch can require old result delivery first.
             * No status byte has left in that case. */
            if (!before_replace(s,x->work.id)) return !e->stop;
            if (!build_status(s)) return false;
        }
        *granted=true;
        flush_side(s);
        if (x->cursor<8) return true;
        /* READY can change during a stalled status. Recheck under the old
         * generation before RUN. If blocked, retain the completed status and
         * service ACKs until space opens or the original JOB deadline trips. */
        if (partial) {
            if (!still_valid(s) || !service_rx(s,1)) return false;
            if (!before_replace(s,x->work.id)) return !e->stop;
        }
    }
    e->next_job=job;
    *granted=true;
    e->blocked_tx=0;
    uint8_t started[GL_META];
    int rc=gl_commit(&e->link,&x->work,launch_linked,s,started);
    if (rc==GL_ERROR || (fresh && rc!=GL_OK)) return stop_runtime(s,STOP_LINK);
    x->waiting=false;
    x->kind=TX_NONE;
    if (rc==GL_OK) {
        if (fresh) e->latest_host=e->turn;
        for (unsigned i=0;i<GL_META;++i) x->wire[i]=started[i];
        reserve(s,TX_STARTED,GL_META,x->waiting_since+RX_GAP_TURNS);
        flush_side(s);
    }
    return service_rx(s,1);
}

/* One header and trailer. No second full-size persistent frame. */
__attribute__((noinline))
static void pin_result(struct runtime_state *s)
{
    struct tx_owner *x=&s->tx;
    struct gl_mcu *m=&s->engine.link;
    const struct gl_slot *q=&m->queue[x->slot];
    x->id=q->id;
    x->job=q->job;
    x->deferred=0;
    gl_proof_parts(x->wire,x->crc,m->session,x->job,x->id,q->data);
    x->until=s->engine.turn+RX_GAP_TURNS;
}

static bool pump_result(struct runtime_state *s,bool *granted)
{
    struct engine *e=&s->engine;
    struct gl_mcu *m=&e->link;
    struct tx_owner *x=&s->tx;
    if (!x->next) {
        if (!m->depth) { e->blocked_tx=0; return true; }
        if (e->rx.used) return stall_tx(s);
        int rc=gl_due(m,e->turn,&x->slot);
        if (rc==GL_ERROR) return stop_runtime(s,m->count[GL_EXPIRE] ? STOP_EXPIRED : STOP_TX);
        if (rc==GL_IDLE) { e->blocked_tx=0; return true; }
        *granted=true;
        if (!(read32(UART_STATUS)&TX_READY)) return stall_tx(s);
        pin_result(s);
    }
    *granted=true;
    if (x->kind || x->slot>=GL_QUEUE || !x->id || m->queue[x->slot].id!=x->id ||
        m->queue[x->slot].job!=x->job || x->next>=GL_RESULT_SIZE)
        return stop_runtime(s,STOP_LINK);
    const struct gl_slot *q=&m->queue[x->slot];
    unsigned start=x->next;
    while (x->next<GL_RESULT_SIZE && x->next-start<64) {
        unsigned i=x->next;
        uint8_t byte=i<16 ? x->wire[i] :
                     i<GL_RESULT_SIZE-2 ? q->data[i-16] : x->crc[i-(GL_RESULT_SIZE-2)];
        if (!emit_one(byte)) break;
        ++x->next;
    }
    if (x->next==start) return stall_tx(s);
    e->blocked_tx=0;
    if (x->next<GL_RESULT_SIZE) return true;
    if (!q->attempts) x->last_first=x->id;
    gl_sent(m,x->slot,e->turn);
    x->next=0;
    if (x->deferred) {
        uint8_t ack[GL_META];
        gl_write(ack,GL_ACK,x->deferred,m->session,x->job,x->id,NULL);
        e->verdict=x->deferred;
        x->deferred=0;
        if (gl_ack(m,ack,sizeof ack)!=GL_OK) return stop_runtime(s,STOP_LINK);
        e->latest_host=e->turn;
    }
    return true;
}
