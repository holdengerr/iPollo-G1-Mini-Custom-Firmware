/* Runs after the existing receive, result, mailbox, watchdog and Timer3
 * work. Each call makes at most one FIFO burst, never a wait loop. */
_Static_assert(OBS_BYTES <= 64 && GL_EVENTS == 12, "wire layout changed");
_Static_assert(OBS_PAGES * 8 == OBS_COUNTERS, "page size");
_Static_assert((OBS_PERIOD & (OBS_PERIOD-1)) == 0 &&
               OBS_INTERVAL % OBS_PERIOD == 0, "observer cadence");

static void freeze_counts(const struct runtime_state *s, struct obs_export *x)
{
    const struct engine *e = &s->engine;
    const struct gl_mcu *m = &e->link;
    x->snap_turn = e->turn;
    x->snap_seq = e->sequence;
    for (unsigned i = 0; i < GL_EVENTS; ++i) x->words[i] = m->count[i];
    x->words[OC_READY_POLLS] = m->ready_polls;
    x->words[OC_CANCEL_FULL] = e->cancelled_full;
    x->words[OC_DEPTH] = m->depth;
    x->words[OC_PEAK] = m->peak;
    for (unsigned i = 0; i < 4; ++i)
        x->words[OC_ACK_ADMITTED+i] = m->ack[i+1];
    x->words[OC_LOST_EVENTS] = x->lost_events;
    x->words[OC_LOST_SNAPSHOTS] = x->lost_snapshots;
    x->words[OC_DEFERS] = x->defers;
    x->words[OC_JOB] = m->job;
    x->page = 1;
}

/* Internal only. Never emit the sentinel to a receiver. */
enum { EXTRACT_AND_ENQUEUE=255 };

/* Physical rows carry ascending first sequence numbers. Find the last
 * row starting no later than seq. The search spans at most TRACE_SIZE. */
static uint32_t oldest_row(const struct engine *e)
{
    return e->log_rows>TRACE_SIZE ? e->log_rows-TRACE_SIZE : 0;
}

static unsigned expand_event(const struct engine *e, uint32_t seq, uint8_t *dst,
                         uint32_t *turn)
{
    uint32_t lo=oldest_row(e), hi=e->log_rows;
    if (lo>=hi) return false;
    if (e->log_rows==e->sequence) lo=seq-1;
    else while (hi-lo>1) {
        uint32_t mid=lo+(hi-lo)/2;
        if (e->log[mid % TRACE_SIZE].sequence<=seq) lo=mid;
        else hi=mid;
    }
    const volatile struct observation *r=&e->log[lo % TRACE_SIZE];
    uint32_t first=r->sequence;
    if (!first || seq<first) return false;
    uint32_t delta=seq-first;
    uint32_t id=r->id;
    uint8_t event=r->event;
    unsigned span=1;
    *turn=r->turn;
    unsigned depth=r->depth;
    if (event==EXTRACT_AND_ENQUEUE) {
        if (delta>1 || !id || depth>=GL_QUEUE || r->verdict) return false;
        event=delta ? GL_ENQUEUE : GL_EXTRACT;
        depth+=delta;
    } else if (event==GL_OBSERVED && r->depth==GL_QUEUE) {
        if (delta>=id || id>64 || r->verdict) return false;
        span=id-delta;
        *turn+=delta/2;
        event=(delta&1u) ? GL_BLOCKED : GL_OBSERVED;
        id=0;
    } else if (delta) return false;
    put32(dst,seq);
    put32(dst+4,*turn);
    put32(dst+8,r->job);
    put32(dst+12,id);
    dst[16]=event;
    dst[17]=(uint8_t)depth;
    dst[18]=r->rescues;
    dst[19]=r->verdict;
    return r->sequence==first ? span : 0;
}

static bool can_export(void)
{
    return (read32(UART_STATUS) & (TX_READY | RX_READY)) == TX_READY;
}

/* Keep a named function boundary for instruction-level measurement. */
__attribute__((noinline))
static void export_slot(struct runtime_state *s,bool result_sent)
{
#if defined(ASYNC_HOSTED) && defined(PAIR_RETRY)
    extern bool muted;
    if (muted) return;
#endif
    const struct engine *e = &s->engine;
    struct obs_export *x = &s->exporter;
    if (!e->link.job || e->stop) return;
    if (x->page && e->turn - x->snap_turn >= OBS_SNAPSHOT_TTL) {
        x->page = 0;
        ++x->lost_snapshots;
        x->gap = 1;
    }
    if (!(e->turn % OBS_INTERVAL)) freeze_counts(s,x);
    if (!x->page && e->sequence == x->through) return;
    if (e->rx.used || e->latest_byte == e->turn || result_sent || !s->rail_valid || s->thermal_hold || !can_export()) {
        ++x->defers;
        return;
    }

    uint8_t frame[OBS_BYTES];
    frame[0] = 0xd5;
    frame[1] = 0x76;
    frame[2] = 1;
    put32(frame+4, e->link.session);
    put32(frame+8, x->packet+1);
    unsigned nevents = 0;
    uint32_t first_turn=0;
    if (x->page) {
        frame[3] = (uint8_t)(15+x->page);
        put32(frame+12, x->snap_turn);
        put32(frame+16, x->snap_seq);
        for (unsigned i=0; i<8; ++i)
            put32(frame+20+4*i, x->words[(x->page-1)*8+i]);
    } else {
        uint32_t oldest=e->log[oldest_row(e) % TRACE_SIZE].sequence;
        if (oldest>x->through+1) {
            x->lost_events += (oldest-1)-x->through;
            x->through = oldest-1;
            x->gap = 1;
        }
        nevents = e->sequence - x->through > 1 ? 2 : 1;
        frame[3] = (uint8_t)nevents;
        for (unsigned i=0; i<nevents; ++i) {
            uint32_t seq = x->through + 1 + i;
            uint32_t turn;
            unsigned remaining=expand_event(e,seq,frame+12+i*20,&turn);
            if (!remaining ||
                e->turn-turn>=OBS_EVENT_TTL) {
                /* Affected batch is censored as a unit. */
                x->lost_events += nevents;
                x->through += nevents;
                x->gap = 1;
                return;
            }
            if (!i) {
                first_turn=turn;
                /* Only a single packed row may be represented. Preserve
                 * both endpoints. The host checks consistency and expands
                 * exactly the frozen suffix, even if its row grows. */
                if (remaining>=3 && remaining<=OBS_RUN_MAX &&
                    remaining<=e->sequence-x->through) {
                    if (expand_event(e,seq+remaining-1,frame+32,&turn)!=1)
                        return;
                    frame[3]=(uint8_t)(OBS_RUN+remaining);
                    break;
                }
            }
        }
        if (nevents == 1)
            for (unsigned i=32; i<52; ++i) frame[i] = 0;
    }
    frame[52] = x->gap;
    frame[53] = (uint8_t)(e->link.saturated || e->sequence == UINT32_MAX);
    uint16_t crc = gl_crc(frame + 2, OBS_BYTES - 4);
    frame[54] = (uint8_t)(crc >> 8);
    frame[55] = (uint8_t)crc;
    /* RX or backpressure during serialization wins. No progress is claimed
     * until every store returns. Delivery on the wire still needs evidence. */
    if (!can_export()) {
        ++x->defers;
        return;
    }
    uint32_t until=x->page ? x->snap_turn+OBS_SNAPSHOT_TTL :
        first_turn+OBS_EVENT_TTL;
    if (!optional_frame(s,frame,OBS_BYTES,x->page ? TX_PAGE : TX_EVENT,until)) ++x->defers;
}
