/* Single foreground writer. Order the previous MMIO store before observing
 * new status. Every returning positive test licenses just one store. */
static void serial_order(void)
{
#ifndef ASYNC_HOSTED
    __asm__ volatile("fence iorw,iorw" ::: "memory");
#endif
}

__attribute__((noinline))
static bool emit_one(uint8_t byte)
{
    serial_order();
    if (!(read32(UART_STATUS)&TX_READY)) return false;
    serial_order();
    write32(FIFO,byte);
    return true;
}

/* Proof payloads live in immutable queue slots. All other frame bytes
 * remain in tx.wire until handoff. Optional traffic can lose a grant before
 * byte zero. After that point the next writer must wait or the session ends. */
static void reserve(struct runtime_state *s,unsigned kind,unsigned bytes,uint32_t deadline)
{
    struct tx_owner *x=&s->tx;
    x->kind=(uint8_t)kind;
    x->cursor=0;
    x->length=(uint8_t)bytes;
    x->until=s->engine.turn+RX_GAP_TURNS;
    if (deadline && deadline<x->until) x->until=deadline;
}

static void flush_side(struct runtime_state *s)
{
    struct tx_owner *x=&s->tx;
    while (x->cursor<x->length) {
        if (!emit_one(x->wire[x->cursor])) return;
        ++x->cursor;
    }
    /* The completed status still owns the line through RUN. */
    if (x->kind==TX_STATUS) return;
    if (x->kind==TX_TEMP) {
        s->export_seq=x->sample;
        if (s->query.echo) s->query.finished=s->query.echo;
    } else if (x->kind==TX_EVENT || x->kind==TX_PAGE) {
        struct obs_export *o=&s->exporter;
        ++o->packet;
        o->gap=0;
        if (x->kind==TX_EVENT) o->through+=(x->wire[3] & (OBS_RUN-1));
        else o->page=o->page==OBS_PAGES ? 0 : o->page+1;
    }
    x->kind=TX_NONE;
}

static bool optional_frame(struct runtime_state *s,const uint8_t *p,unsigned size,
                           unsigned kind,uint32_t until)
{
    struct tx_owner *x=&s->tx;
    if (x->kind || x->next || x->waiting || size>sizeof x->wire) return false;
    for (unsigned i=0;i<size;++i) x->wire[i]=p[i];
    reserve(s,kind,size,until);
    x->sample=s->sample_seq;
    flush_side(s);
    if (x->cursor) return true;
    x->kind=TX_NONE;
    return false;
}
