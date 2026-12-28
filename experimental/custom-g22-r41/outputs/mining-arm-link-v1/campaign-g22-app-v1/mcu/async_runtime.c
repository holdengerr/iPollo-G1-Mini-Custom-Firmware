#include "cadence.h"
#define GL_SESSION 8421221u
#define GL_CORE_TARGET 1060u
#include "campaign_engine.h"
#include "query.h"
/* Separate offline async runtime with rate-limited stock timer3 service. */
#include <stdbool.h>
#include <stdint.h>
enum async_phase { ASYNC_IDLE, ASYNC_RUNNING, ASYNC_ACK_PENDING, ASYNC_FAULT };
enum { ASYNC_WORK_BYTES = GL_WORK, ASYNC_RESULT_BYTES = GL_RESULT };

enum {
    FIFO = 0x4f000480u, UART_STATUS = 0x4f000494u,
    RESULT_SLOT = 0x4f000208u, READY = 0x41000084u,
    PROGRESS = 0x41000030u, RUN = 0x41000000u,
    NONCE_HI = 0x4100008cu, NONCE_LO = 0x41000088u,
    PROOF = 0x41000100u, RX_READY = 1u, TX_READY = 0x40u,
    MAX_TURNS = 0x40000000u,
    THERMAL_SAMPLE_INTERVAL = 0x10000u,
    TIMER3_NOTICE = 0x3de8u, TIMER_CONTROL = 0x4f000020u,
    TIMER_SERVICE_MASK = 0x4f00002cu, TIMER_PENDING = 0x4f000054u,
    TIMER_ACK = 0x4f000060u, GPIO_CONTROL = 0x4f000004u,
    TIMER3_BIT = 8u, GPIO_SELECTOR3_BIT = 0x800u,
    TIMER3_CHUNK = 1024u, TIMER3_MAX_EVENTS = 8192u,
    WATCHDOG_EQUAL_LIMIT = 6u, WATCHDOG_RESCUE_LIMIT = 3u,
    META_2C = 0x4100002cu,
    MAILBOX_DATA0 = 0x4f000260u, MAILBOX_DATA1 = 0x4f000264u,
    MAILBOX_COMMAND = 0x4f000268u, CORE_READ_COMMAND = 0xc0018b02u
};

#ifndef TIMER3_MIN_EVENT_GAP
#define TIMER3_MIN_EVENT_GAP UINT32_C(0x1000000)
#endif

#ifndef PROGRESS_SAMPLE_INTERVAL
#define PROGRESS_SAMPLE_INTERVAL UINT32_C(0x20000)
#endif

/* The RX buffer holds exactly one proposed JOB. ACKs and the first three
 * bytes of each subsequent frame have their own scratch area. One host
 * dispatcher must wait for STARTED before emitting a subsequent JOB. */
enum tx_kind { TX_NONE,TX_STATUS,TX_STARTED,TX_TEMP,TX_PAGE,TX_EVENT };
struct tx_owner {
    uint32_t until, sample;
    uint8_t wire[OBS_BYTES], cursor, length, kind;
    struct gl_frame work;
    uint32_t job, id, waiting_since, ack_ceiling, last_first;
    uint8_t meta[GL_META], crc[2];
    uint8_t slot, next, deferred;
    bool waiting, began_pending;
};

_Static_assert(GL_RESULT_SIZE==204 && GL_META==18 && 8+GL_META<=OBS_BYTES && OBS_BYTES<=64,
               "UART grant and frame sizes");
_Static_assert(GL_QUEUE==4 && sizeof(struct gl_slot)==200, "slot layout");

struct runtime_state {
    struct { enum async_phase phase; uint32_t generation; } core;
    struct engine engine;
    struct obs_export exporter;
    uint8_t telemetry[4];
    uint32_t thermal_counter;
    bool thermal_hold;
    bool first_asic_touch;
    uint32_t timer3_gap_remaining;
    uint16_t timer3_events;
    bool timer3_saw_low_after_ack;
    uint32_t ready_low_turns;
    uint32_t progress_last;
    uint16_t progress_samples;
    bool progress_changed;
    uint8_t watchdog_equal_samples;
    uint8_t watchdog_rescues;
    bool watchdog_limit;
    uint8_t mailbox_word[2];
    volatile struct { uint32_t intent, returned, turn, depth; } trip;
    bool rail_valid;
    uint32_t sample_seq, sample_turn, export_seq;
    uint16_t sample_bcd;
    uint8_t observer_held;
    struct tx_owner tx;
    struct tc_cadence cadence;
    struct tq_device query;
    uint32_t idle_polls; /* elapsed startup polls before sequenced turn 0 */
};

/* The original foreground reads c0:8b through its regulator GPIO bus. The
 * custom seam replaces that foreground; link the independently reconstructed
 * bus reader and service only this exact read request. */
uint8_t g1_regulator_read(uint8_t address, uint8_t command, uint32_t data,
                          uint8_t count);

__attribute__((section(".seam.session")))
static struct runtime_state state;

uint32_t d_runtime_endpoint(void);
void g1_reset_asic_gates(void);

#ifdef ASYNC_HOSTED
uint32_t async_host_read32(uint32_t address);
void async_host_write32(uint32_t address, uint32_t value);
uint8_t async_host_read8(uint32_t address);
void async_host_write8(uint32_t address, uint8_t value);
uint16_t async_host_sensor0(void);
uint16_t async_host_sensor1(void);
void async_host_gate_clocks(void);
static uint32_t read32(uint32_t address) { return async_host_read32(address); }
static void write32(uint32_t address, uint32_t value) { async_host_write32(address, value); }
static uint8_t read8(uint32_t address) { return async_host_read8(address); }
static void write8(uint32_t address, uint8_t value) { async_host_write8(address, value); }
static uint16_t sensor0(void) { return async_host_sensor0(); }
static uint16_t sensor1(void) { return async_host_sensor1(); }
static void gate_clocks(void) { async_host_gate_clocks(); }
#else
static uint32_t read32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

static void write32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}
static uint8_t read8(uint32_t address)
{
    return *(volatile const uint8_t *)(uintptr_t)address;
}
static void write8(uint32_t address, uint8_t value)
{
    *(volatile uint8_t *)(uintptr_t)address = value;
}

extern uint16_t g1_sample_sensor0_bcd(void);
static uint16_t sensor0(void) { return g1_sample_sensor0_bcd(); }
extern uint16_t g1_sample_sensor1_bcd(void);
static uint16_t sensor1(void) { return g1_sample_sensor1_bcd(); }
extern void source_stop_control(void);
static void gate_clocks(void) { source_stop_control(); }
#endif

#include "sense.inc"
static bool leases(struct runtime_state *);
static bool stop_runtime(struct runtime_state *, enum stop_code);

static bool launch_permit(struct runtime_state *);
/* This window starts at the previous thermal check. Intermediate checks
 * must not buy another 50 ms, or refresh the two sample timestamps. */
struct run_window {
    uint64_t at;
    uint32_t tick;
};

static struct run_window run_begin(const struct runtime_state *s)
{
    return (struct run_window){s->cadence.witness_ms,s->cadence.tick};
}

static bool run_fresh(struct runtime_state *s,const struct run_window *w)
{
    struct tc_cadence *c=&s->cadence;
    if (!launch_permit(s)) return false;
    if (!s->sample_seq || s->thermal_hold || !c->reference || !tc_now(c) ||
        c->witness_ms-w->at>TC_STEP_MS ||
        c->tick-w->tick>TC_STEP_MS+2*TC_SKEW_MS ||
        c->witness_ms-c->sampled_ms>=TC_PERIOD_MS ||
        c->tick-c->sample_tick>=TC_PERIOD_MS)
        return stop_runtime(s,STOP_SENSOR);
    return true;
}

static bool protected_reset(struct runtime_state *,const struct run_window *);
static bool service_core_mailbox(struct runtime_state *s)
{
    if (!leases(s)) return false;
    const uint32_t command = read32(MAILBOX_COMMAND);
    if (!command) return true;
    if (!sense_request(command)) return false;
    s->rail_valid = false;
    s->mailbox_word[0] = s->mailbox_word[1] = 0;
    const uint8_t ok = g1_regulator_read(0xc0u, 0x8bu,
                                         (uint32_t)(uintptr_t)s->mailbox_word, 2u);
    const uint32_t data = ok == 1u ? ((uint32_t)s->mailbox_word[0] << 24) |
                               ((uint32_t)s->mailbox_word[1] << 16) : 0u;
    /* Stock publishes both result words before clearing the command. Zero is
     * rejected by the existing Linux monitor if the physical read failed. */
    write32(MAILBOX_DATA0, data);
    write32(MAILBOX_DATA1, 0u);
    write32(MAILBOX_COMMAND, 0u);
    const unsigned raw = ((unsigned)s->mailbox_word[1] << 8) | s->mailbox_word[0];
    if (ok != 1u || raw < 950u || raw > 1150u || raw + 10u < GL_CORE_TARGET)
        return false;
    s->engine.latest_rail = s->engine.turn;
    s->rail_valid = true;
    return true;
}

/* The stock timer3 IRQ/foreground MMIO order, translated to polling because
 * the custom seam masks MIE. This is the same ordered body as dwell v4. */
static bool timer3_service_once(void)
{
    if ((read32(TIMER_PENDING) & TIMER3_BIT) == 0) return false;
    write32(TIMER_SERVICE_MASK, read32(TIMER_SERVICE_MASK) & 7u);
    write32(TIMER_ACK, TIMER3_BIT);
    write8(TIMER3_NOTICE, 1u);
    write32(TIMER_SERVICE_MASK, read32(TIMER_SERVICE_MASK) | TIMER3_BIT);
    if (read8(TIMER3_NOTICE) != 0) {
        write8(TIMER3_NOTICE, 0u);
        write32(TIMER_CONTROL, 0u);
        write32(TIMER_CONTROL, 3u);
        if ((read32(GPIO_CONTROL) & GPIO_SELECTOR3_BIT) != 0)
            write32(GPIO_CONTROL, read32(GPIO_CONTROL) & ~GPIO_SELECTOR3_BIT);
        else
            write32(GPIO_CONTROL, read32(GPIO_CONTROL) | GPIO_SELECTOR3_BIT);
    }
    return true;
}

static bool timer3_step(struct runtime_state *s)
{
#ifdef ASYNC_HOSTED
    volatile unsigned register_only = TIMER3_CHUNK;
    while (--register_only) { }
#else
    unsigned register_only = TIMER3_CHUNK;
    __asm__ volatile("1: addi %0,%0,-1\n bnez %0,1b" : "+r"(register_only) : : "memory");
#endif
    s->timer3_gap_remaining = s->timer3_gap_remaining > TIMER3_CHUNK ?
        s->timer3_gap_remaining - TIMER3_CHUNK : 0;
    if ((read32(TIMER_PENDING) & TIMER3_BIT) == 0) {
        s->timer3_saw_low_after_ack = true;
        return true;
    }
    if (s->timer3_gap_remaining != 0) return true;
    if (!s->timer3_saw_low_after_ack) {
        return false;
    }
    if (s->timer3_events >= TIMER3_MAX_EVENTS) {
        return false;
    }
    if (timer3_service_once()) {
        ++s->timer3_events;
        s->timer3_saw_low_after_ack = false;
        s->timer3_gap_remaining = TIMER3_MIN_EVENT_GAP;
        /* Preserve v3's event word while its 10-bit count and 4-bit
         * generation fit. Otherwise use a distinct extended event word.
         * ARM/RUN/RESULT/DONE and terminal witnesses remain unchanged. */
        if (s->core.phase == ASYNC_RUNNING ||
            (s->core.phase == ASYNC_ACK_PENDING &&
             s->core.generation <= 240u)) {
            uint32_t progress = s->watchdog_rescues != 0 ? 3u :
                                s->progress_samples == 0 ? 0u :
                                s->progress_changed ? 2u : 1u;
            if (s->core.generation <= 15u && s->timer3_events <= 1023u) {
                uint32_t base = UINT32_C(0x4dd40000) + (progress << 16);
                write32(RESULT_SLOT, base |
                        (((uint32_t)s->timer3_events & 0x300u) << 6) |
                        (((uint32_t)s->core.phase & 3u) << 12) |
                        ((s->core.generation & 15u) << 8) |
                        (s->timer3_events & 0xffu));
            } else if (s->core.generation <= 127u && s->timer3_events <= 4095u) {
                write32(RESULT_SLOT, UINT32_C(0x4e000000) |
                        ((progress & 3u) << 22) |
                        (((uint32_t)s->core.phase & 3u) << 20) |
                        ((s->core.generation & 0x7fu) << 12) |
                        (s->timer3_events & 0xfffu));
            } else {
                /* Hour-v8 full-width event marker: prefix 0x50..0x52
                 * carries count[13:12], with 8-bit generation and count
                 * low 12 bits. Caps above prevent either field wrapping. */
                write32(RESULT_SLOT, UINT32_C(0x50000000) |
                        (((uint32_t)s->timer3_events >> 12) << 24) |
                        ((progress & 3u) << 22) |
                        (((uint32_t)s->core.phase & 3u) << 20) |
                        ((s->core.generation & 0xffu) << 12) |
                        (s->timer3_events & 0xfffu));
            }
        }
    }
    return true;
}

static bool valid_bcd(uint16_t value)
{
    for (unsigned shift = 0; shift < 16; shift += 4)
        if (((value >> shift) & 15u) > 9u) return false;
    return true;
}

#include "sensor.inc"
#include "emit.inc"
static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24); p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8); p[3] = (uint8_t)value;
}

static bool build_status(struct runtime_state *s)
{
    uint16_t display=sensor0();
    if (!valid_bcd(display)) return stop_runtime(s,STOP_SENSOR);
    struct tx_owner *x=&s->tx;
    uint8_t *p=x->wire;
    p[0]=0xff; p[1]=0x55; p[2]=3; p[3]=0;
    p[4]=(uint8_t)(display>>8);
    p[5]=(uint8_t)display;
    uint16_t crc=gl_crc(p+2,4);
    p[6]=(uint8_t)(crc>>8); p[7]=(uint8_t)crc;
    reserve(s,TX_STATUS,8,x->waiting_since+RX_GAP_TURNS);
    return true;
}

static bool status_before_run(struct runtime_state *s)
{
    const struct tx_owner *x=&s->tx;
    if (x->kind!=TX_STATUS || x->cursor!=8) return false;
    s->telemetry[0]=x->wire[4];
    s->telemetry[1]=x->wire[5];
    s->telemetry[2]=s->telemetry[3]=0;
    return true;
}

static bool stage_run(void *context, const uint8_t work[ASYNC_WORK_BYTES])
{
    struct runtime_state *s = context;
    struct run_window window=run_begin(s);
    if (!launch_permit(s) || !status_before_run(s)) return false;
    write32(RESULT_SLOT, UINT32_C(0x4dc70000) | (s->core.generation & 0xffffu));
    if (!s->first_asic_touch) {
        if (read32(READY) & 1u) return false;
        s->first_asic_touch = true;
    }
    /* Stock work order: four metadata words, 59 descending work words,
     * final work word, one progress baseline read, then RUN=1. */
    write32(0x41000090u, be32(work + 0xfe));
    write32(0x41000094u, be32(work + 0xfa));
    write32(0x41000028u, be32(work + 0xf6));
    write32(0x4100002cu, be32(work + 0xf2));
    for (unsigned i = 0; i < 59; ++i)
        write32(0x410002e8u - 4u*i, be32(work + 6u + 4u*i));
    write32(0x410002ecu, (uint32_t)work[4] << 8 | work[5]);
    s->progress_last = read32(PROGRESS); /* Existing pre-RUN baseline read. */
    s->ready_low_turns = 0;
    s->progress_samples = 0;
    s->progress_changed = false;
    s->watchdog_equal_samples = s->watchdog_rescues = 0;
    s->watchdog_limit = false;
    if (!run_fresh(s,&window)) return false;
    write32(RUN, 1u);
    write32(RESULT_SLOT, UINT32_C(0x4dc20000) | (s->core.generation & 0xffffu));
    return true;
}

static bool ready_once(void *context, bool *ready)
{
    struct runtime_state *s = context;
    *ready = (read32(READY) & 1u) != 0;
    if (*ready) {
        write32(RESULT_SLOT, UINT32_C(0x4dc80000) | (s->core.generation & 0xffffu));
    } else if (++s->ready_low_turns == PROGRESS_SAMPLE_INTERVAL) {
        /* This is the sole extra ASIC operation versus v2: a stock-used,
         * sparse 32-bit PROGRESS read after RUN while READY remains low. */
        uint32_t value = read32(PROGRESS);
        if (value != s->progress_last) {
            s->progress_changed = true;
            s->watchdog_equal_samples = 0;
        } else if (s->watchdog_equal_samples < WATCHDOG_EQUAL_LIMIT) {
            ++s->watchdog_equal_samples;
        }
        s->progress_last = value;
        if (s->progress_samples != UINT16_MAX) ++s->progress_samples;
        s->ready_low_turns = 0;
        if (s->watchdog_equal_samples == WATCHDOG_EQUAL_LIMIT) {
            s->watchdog_equal_samples = 0;
            if (s->thermal_hold) return false;
            if (s->watchdog_rescues == WATCHDOG_RESCUE_LIMIT) {
                s->watchdog_limit = true;
                return false;
            }
            /* Stock rescue transaction order; sparse sampling remains v6's
             * existing foreground schedule because timer0 IRQ is masked. */
            struct run_window window=run_begin(s);
            if (!protected_reset(s,&window)) return false;
            for (unsigned i = 0; i < 20u; ++i) write32(READY, 0u);
            write32(META_2C, read32(META_2C) + UINT32_C(0x10000));
            if (!run_fresh(s,&window)) return false;
            write32(RUN, 1u);
            ++s->watchdog_rescues;
            if (s->core.generation <= 15u)
                write32(RESULT_SLOT, UINT32_C(0x4dd70000) |
                        ((s->core.generation & 15u) << 8) | s->watchdog_rescues);
            else if (s->core.generation <= 127u)
                write32(RESULT_SLOT, UINT32_C(0x4e000000) | (3u << 22) |
                        (3u << 20) | ((s->core.generation & 0x7fu) << 12) |
                        s->watchdog_rescues);
            else
                write32(RESULT_SLOT, UINT32_C(0x50000000) | (3u << 22) |
                        (3u << 20) | ((s->core.generation & 0xffu) << 12) |
                        s->watchdog_rescues);
        }
    }
    return true;
}

static bool collect(void *context, uint8_t frame[ASYNC_RESULT_BYTES])
{
    struct runtime_state *s = context;
    frame[0] = 0xff; frame[1] = 0x55; frame[2] = 4;
    frame[3] = s->engine.link.current[3];
    for (unsigned i = 0; i < 44; ++i) {
        uint32_t address = i == 0 ? NONCE_HI : i == 1 ? NONCE_LO : PROOF + 4u*(i-2u);
        put32(frame + 4u + 4u*i, read32(address));
    }
    for (unsigned i = 0; i < 4; ++i) frame[180+i] = s->telemetry[i];
    write32(READY, 0u);
    uint16_t crc = gl_crc(frame + 2, 182);
    frame[184] = (uint8_t)(crc >> 8); frame[185] = (uint8_t)crc;
    return true;
}

#include "foreground.inc"
