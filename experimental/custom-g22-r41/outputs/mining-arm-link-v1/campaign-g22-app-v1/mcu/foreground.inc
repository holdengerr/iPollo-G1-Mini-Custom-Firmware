#include "export.inc"
/* Compiled after the pinned low-level functions, in place of the original
 * untagged parser, synchronous core and foreground loop. */
static void observe(struct runtime_state *s, unsigned event_code, uint32_t job, uint32_t id)
{
    struct engine *e = &s->engine;
    if (e->sequence == UINT32_MAX) return;
    uint32_t seq = e->sequence + 1;
    /* The foreground is the only writer and expands records before publishing
     * a frame. A full READY observation has no result ID. Store the exact
     * span in that unused field, never a guessed number of distinct proofs. */
    /* Never predict enqueue before the successful callback. */
    if (event_code==GL_ENQUEUE && e->log_rows && id) {
        volatile struct observation *last=&e->log[(e->log_rows-1)%TRACE_SIZE];
        if (last->event==GL_EXTRACT && last->sequence==e->sequence &&
            last->turn==e->turn && last->job==job && last->id==id &&
            last->rescues==s->watchdog_rescues && last->depth<GL_QUEUE &&
            last->depth+1==e->link.depth) {
            last->event=EXTRACT_AND_ENQUEUE;
            e->sequence=seq;
            return;
        }
    }
    bool full = (event_code==GL_OBSERVED || event_code==GL_BLOCKED) &&
                e->link.depth==GL_QUEUE && !id;
    if (full && e->log_rows) {
        volatile struct observation *last = &e->log[(e->log_rows-1) % TRACE_SIZE];
        uint32_t span = last->id;
        if (last->event==GL_OBSERVED && last->depth==GL_QUEUE &&
            last->job==job && last->rescues==s->watchdog_rescues &&
            span && span<64 && seq-last->sequence==span &&
            event_code==((span&1u) ? GL_BLOCKED : GL_OBSERVED) &&
            e->turn-last->turn==span/2) {
            /* A previously exported prefix is immutable. The new suffix
             * describes one additional explicit callback. */
            last->id = span+1;
            e->sequence = seq;
            return;
        }
    }
    volatile struct observation *o = &e->log[e->log_rows % TRACE_SIZE];
    o->sequence = 0;
    o->turn = e->turn;
    o->job = job;
    o->id = full && event_code==GL_OBSERVED ? 1u : id;
    o->event = (uint8_t)event_code;
    o->depth = e->link.depth;
    o->rescues = s->watchdog_rescues;
    o->verdict = event_code == GL_RETIRE ? e->verdict : 0;
    o->sequence = seq;
    ++e->log_rows;
    e->sequence = seq;
}

static void trace_event(void *ctx, enum gl_event what, uint32_t job, uint32_t id, uint8_t depth)
{
    (void)depth;
    observe(ctx, what, job, id);
}

#include "protect.inc"

static bool launch_linked(void *ctx, const uint8_t *work)
{
    struct runtime_state *s = ctx;
    if (!thermal_ok(s)) return stop_runtime(s, STOP_SENSOR);
    s->core.generation = s->engine.next_job;
    if (!stage_run(s, work)) return stop_runtime(s, STOP_LINK);
    s->core.phase = ASYNC_RUNNING;
    return true;
}

static bool before_replace(struct runtime_state *s, uint32_t cutoff)
{
    struct gl_mcu *m = &s->engine.link;
    if (!m->job) return true;
    /* Sample the old latch without advancing the sparse watchdog. A READY
     * edge after this sample cannot be attributed by firmware alone. */
    bool ready = (read32(READY) & 1u) != 0;
    int rc = gl_capture(m, ready, collect, s);
    if (rc == GL_ERROR) return stop_runtime(s, STOP_CAPTURE);
    if (!ready || rc == GL_OK) return true;
    /* Full with a held latch. A refresh can retry. For a clean replacement
     * explicitly extract and discard the cancelled slot before RUN, never
     * carry an observed old latch into the new generation. */
    if (m->job >= cutoff) return false;
    uint8_t dropped[GL_RESULT];
    if (!collect(s, dropped)) return stop_runtime(s, STOP_CAPTURE);
    ++s->engine.cancelled_full;
    observe(s, E_CLEAN_FULL_DROP, m->job, 0);
    return true;
}

#include "input.inc"
#include "arbitrate.inc"

static bool engine_init(struct runtime_state *s, bool thermal_hold)
{
    volatile unsigned char *clear = (volatile unsigned char *)s;
    for (unsigned i = 0; i < sizeof *s; ++i) clear[i] = 0;
    if (d_runtime_endpoint() != UINT32_C(0x5b95fcd3))
        return stop_runtime(s, STOP_ENDPOINT);
    s->thermal_hold = thermal_hold;
    s->timer3_saw_low_after_ack = true;
    if (!gl_mcu_init(&s->engine.link, GL_SESSION, RETRY_TURNS))
        return stop_runtime(s, STOP_LINK);
    s->engine.link.trace_ctx = s;
    s->engine.link.trace = trace_event;
    /* Refuse to inherit an already-pending bootstrap request. */
    if (read32(MAILBOX_COMMAND)) return stop_runtime(s, STOP_RAIL);
    write32(RESULT_SLOT, UINT32_C(0x4dc10001));
    return true;
}

/* One foreground, one grant, no extra reads of the thermal peripheral.
 * The pair of turn fields describes queueing in turns, never wall time. */
enum { TEMP_LEN=24, TEMP_MAX_DELAY=1024 };
/* A temperature packet is optional before byte zero. Once committed,
 * block neither a retry nor expiry by granting beyond its first due turn.
 * MAX_TURNS bounds addition, and reaching the deadline stops before TX. */
enum { TEMP_TURN_MARGIN=1 };
_Static_assert(MAX_TURNS<=UINT32_MAX-TEMP_MAX_DELAY,"temperature horizon");
static uint32_t thermal_span(const struct runtime_state *s)
{
    const struct gl_mcu *m=&s->engine.link;
    uint32_t sample_age=s->engine.turn-s->sample_turn;
    if (sample_age>=TEMP_MAX_DELAY) return 0;
    uint32_t span=TEMP_MAX_DELAY-sample_age;
    if (!m->depth) return span;
    for (unsigned i=0;i<GL_QUEUE;++i) {
        const struct gl_slot *q=&m->queue[i];
        if (!q->id) continue;
        if (!q->attempts) return 0;
        uint32_t age=s->engine.turn-q->last_tx;
        uint32_t wait=m->retry_ticks;
        if (age>=wait) return 0;
        if (span>wait-age) span=wait-age;
    }
    return span;
}

/* Preserve the separate full-lease predicate for existing callers. */
static inline bool thermal_room(const struct runtime_state *s)
{
    uint32_t age=s->engine.turn-s->sample_turn;
    return age<TEMP_MAX_DELAY && thermal_span(s)==TEMP_MAX_DELAY-age;
}

static bool export_temperature(struct runtime_state *s)
{
    struct engine *e=&s->engine;
    if (!s->sample_seq || s->export_seq==s->sample_seq || !s->rail_valid ||
        e->turn-s->sample_turn>=TEMP_MAX_DELAY || s->thermal_hold ||
        e->rx.used || e->latest_byte==e->turn) return false;
    uint32_t span=thermal_span(s);
    unsigned bytes=s->query.echo ? TQ_TEMP_SIZE : TEMP_LEN;
    if (span<bytes+TEMP_TURN_MARGIN || !can_export()) return false;
    uint8_t p[TQ_TEMP_SIZE]={0xd5,0x77,1,1};
    put32(p+4,e->link.session);
    put32(p+8,s->sample_seq);
    put32(p+12,s->sample_turn);
    put32(p+16,e->turn);
    p[20]=(uint8_t)(s->sample_bcd>>8);
    p[21]=(uint8_t)s->sample_bcd;
    unsigned n=TEMP_LEN;
    if (s->query.echo) {
        p[2]=3;
        tq_pack(p+22,s->query.echo);
        n=TQ_TEMP_SIZE;
    }
    uint16_t crc=gl_crc(p+2,n-4);
    p[n-2]=(uint8_t)(crc>>8);
    p[n-1]=(uint8_t)crc;
    return optional_frame(s,p,n,TX_TEMP,e->turn+span);
}

_Static_assert(OBS_EVENT_TTL > GL_ATTEMPTS*RETRY_TURNS,"retry coverage");
static bool engine_step(struct runtime_state *s)
{
    struct engine *e = &s->engine;
    struct gl_mcu *m = &e->link;
    if (!leases(s)) return false;
    if ((s->tx.kind || s->tx.next) && e->turn>=s->tx.until)
        return stop_runtime(s,STOP_TX);
    if (s->tx.waiting && e->turn-s->tx.waiting_since>=RX_GAP_TURNS)
        return stop_runtime(s,STOP_TX);
    if (!thermal_ok(s)) return stop_runtime(s, STOP_SENSOR);
    if ((e->turn & 63u) == 0u && !service_core_mailbox(s))
        return stop_runtime(s, STOP_RAIL);
    /* Reserve two polls around launch within the original 64-byte limit. */
    if (!service_rx(s,62)) return false;
    bool tx_reserved=false;
    if (!control_grant(s,&tx_reserved)) return false;
    /* If launch is waiting, separate a full-frame validation from an old
     * READY copy even while TX is stalled. No competing JOB is allowed. */
    if (s->tx.waiting && !service_rx(s,1)) return false;
    if (m->job) {
        uint8_t previous = s->watchdog_rescues;
        bool ready = false;
        if (!ready_once(s, &ready))
            return stop_runtime(s, s->watchdog_limit ? STOP_WATCHDOG : STOP_SENSOR);
        if (s->watchdog_rescues != previous) observe(s, E_RESCUE, m->job, 0);
        if (gl_capture(m, ready, collect, s) == GL_ERROR)
            return stop_runtime(s, STOP_CAPTURE);
        /* A newly arrived byte before a first burst takes priority.
         * No frame can complete on this poll from an empty parser. */
        if (ready && !tx_reserved && !s->tx.waiting && !s->tx.next && !e->rx.used &&
            !service_rx(s,1)) return false;
        if (!tx_reserved && !pump_result(s,&tx_reserved)) return false;
    }
    tx_reserved=tx_reserved || s->tx.waiting;
    if (!timer3_step(s)) return stop_runtime(s, STOP_TIMER);
    /* Counters freeze after foreground service even when the grant is busy.
     * An occupied queue by itself consumes no TX capacity between retries. */
    /* Reserve the next thermal slot before opening a new observer frame.
     * Freeze counters now. A held grant can move once, never accumulate.
     * The hold lasts one thermal slot plus one turn per thermal byte.
     * If the line is still busy, the deferred offer lapses. */
    unsigned phase=e->turn % OBS_PERIOD;
    if (!phase) {
        bool due=s->exporter.page || s->exporter.through!=e->sequence ||
                 !(e->turn % OBS_INTERVAL);
        s->observer_held=e->link.job && due && !tx_reserved &&
                         s->sample_seq!=s->export_seq;
        if (s->observer_held) s->observer_held=s->query.echo ? TQ_TEMP_SIZE+1 : TEMP_LEN+1;
        export_slot(s,tx_reserved || s->observer_held);
    } else if (phase==s->observer_held && s->observer_held) {
        s->observer_held=false;
        if (!tx_reserved && s->sample_seq==s->export_seq)
            export_slot(s,false);
    }
    else if (!tx_reserved && (e->turn & 63u)==1) (void)export_temperature(s);
    ++e->turn;
    return true;
}

#include "first_rail.inc"
#include "park.inc"

void seam_layout_entry_c(void)
{
#ifdef ASYNC_HOSTED
    bool hold = false;
#else
    bool hold = *(volatile const uint8_t *)(uintptr_t)0x6de4u != 0;
#endif
    if (engine_init(&state, hold) && first_rail(&state))
        while (engine_step(&state)) { }
    sense_park(&state);
#ifndef ASYNC_HOSTED
    for (;;) __asm__ volatile("" : : : "memory");
#endif
}

#ifndef ASYNC_HOSTED
_Static_assert(offsetof(struct runtime_state,engine.turn)==1460,"turn");
_Static_assert(offsetof(struct runtime_state,engine.sequence)==1480,"sequence");
_Static_assert(offsetof(struct runtime_state,engine.log)==1500,"event log");
#endif

#ifndef ASYNC_HOSTED
_Static_assert(offsetof(struct runtime_state,trip)==2304, "trip offset");
_Static_assert(offsetof(struct runtime_state,rail_valid)==2320, "valid offset");
#endif

#ifndef ASYNC_HOSTED
_Static_assert(offsetof(struct runtime_state,engine.link.queue)==104,"queue model");
_Static_assert(offsetof(struct runtime_state,engine.link.depth)==100,"depth model");
_Static_assert(offsetof(struct runtime_state,tx)==2340,"owner model");
#endif
