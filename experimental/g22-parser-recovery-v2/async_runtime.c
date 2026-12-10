/* Separate offline async runtime with rate-limited stock timer3 service. */
#include <stdbool.h>
#include <stdint.h>
#include "async_core.h"
#ifndef ASYNC_MAX_GENERATIONS
#define ASYNC_MAX_GENERATIONS 65535u
#endif

enum {
    FIFO = 0x4f000480u, UART_STATUS = 0x4f000494u,
    RESULT_SLOT = 0x4f000208u, READY = 0x41000084u,
    PROGRESS = 0x41000030u, RUN = 0x41000000u,
    NONCE_HI = 0x4100008cu, NONCE_LO = 0x41000088u,
    PROOF = 0x41000100u, RX_READY = 1u, TX_READY = 0x40u,
    TX_POLL_BUDGET = 0x800000u, MAX_TURNS = 0x40000000u,
    THERMAL_SAMPLE_INTERVAL = 0x10000u,
    TIMER3_NOTICE = 0x3de8u, TIMER_CONTROL = 0x4f000020u,
    TIMER_SERVICE_MASK = 0x4f00002cu, TIMER_PENDING = 0x4f000054u,
    TIMER_ACK = 0x4f000060u, GPIO_CONTROL = 0x4f000004u,
    TIMER3_BIT = 8u, GPIO_SELECTOR3_BIT = 0x800u,
    TIMER3_CHUNK = 1024u, TIMER3_MAX_EVENTS = 8192u,
    MAX_WORK_GENERATIONS = ASYNC_MAX_GENERATIONS,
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

struct runtime_state {
    struct async_core core;
    uint8_t input[ASYNC_WORK_BYTES];
    uint16_t input_count;
    uint16_t expected_length;
    uint8_t input_phase;
    uint8_t partial_work_defer_turns;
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
extern void g1_set_clock_control_words(void);
static void gate_clocks(void) { g1_set_clock_control_words(); }
#endif

static void service_core_mailbox(struct runtime_state *s)
{
    if (read32(MAILBOX_COMMAND) != CORE_READ_COMMAND) return;
    s->mailbox_word[0] = s->mailbox_word[1] = 0;
    const uint8_t ok = g1_regulator_read(0xc0u, 0x8bu,
                                         (uint32_t)(uintptr_t)s->mailbox_word, 2u);
    const uint32_t data = ok ? ((uint32_t)s->mailbox_word[0] << 24) |
                               ((uint32_t)s->mailbox_word[1] << 16) : 0u;
    /* Stock publishes both result words before clearing the command. Zero is
     * rejected by the existing Linux monitor if the physical read failed. */
    write32(MAILBOX_DATA0, data);
    write32(MAILBOX_DATA1, 0u);
    write32(MAILBOX_COMMAND, 0u);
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
        write32(RESULT_SLOT, UINT32_C(0x4dd4fffc));
        return false;
    }
    if (s->timer3_events >= TIMER3_MAX_EVENTS) {
        write32(RESULT_SLOT, UINT32_C(0x4dd4fffd));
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

static bool thermal_ok(void *context)
{
    struct runtime_state *s = context;
    if (++s->thermal_counter != 1u && s->thermal_counter != THERMAL_SAMPLE_INTERVAL)
        return !s->thermal_hold;
    s->thermal_counter = 1;
    uint16_t value = sensor1();
    if (!valid_bcd(value) || value >= 0x1951u) {
        s->thermal_hold = true;
        gate_clocks();
        return false;
    }
    if (value < 0x1650u) s->thermal_hold = false;
    return !s->thermal_hold;
}

static uint16_t crc16(const uint8_t *data, unsigned count)
{
    uint16_t crc = 0;
    for (unsigned i = 0; i < count; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned b = 0; b < 8; ++b)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u));
    }
    return crc;
}

static bool send_bytes(const uint8_t *bytes, unsigned count)
{
    unsigned budget = TX_POLL_BUDGET;
    for (unsigned offset = 0; offset < count;) {
        if (!budget--) return false;
        if ((read32(UART_STATUS) & TX_READY) == 0) continue;
        unsigned batch = count - offset < 64u ? count - offset : 64u;
        for (unsigned i = 0; i < batch; ++i)
            write32(FIFO, bytes[offset++]);
    }
    return true;
}

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24); p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8); p[3] = (uint8_t)value;
}

static bool status_before_run(struct runtime_state *s)
{
    uint16_t display = sensor0();
    if (!valid_bcd(display)) { gate_clocks(); return false; }
    s->telemetry[0] = (uint8_t)(display >> 8);
    s->telemetry[1] = (uint8_t)display;
    s->telemetry[2] = s->telemetry[3] = 0;
    uint8_t frame[8] = {0xff, 0x55, 3, 0, s->telemetry[0], s->telemetry[1], 0, 0};
    uint16_t crc = crc16(frame + 2, 4);
    frame[6] = (uint8_t)(crc >> 8); frame[7] = (uint8_t)crc;
    return send_bytes(frame, 8);
}

static bool stage_run(void *context, const uint8_t work[ASYNC_WORK_BYTES])
{
    struct runtime_state *s = context;
    if (!status_before_run(s)) return false;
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
    write32(RUN, 1u);
    write32(RESULT_SLOT, UINT32_C(0x4dc20000) | (s->core.generation & 0xffffu));
    return true;
}

static bool accept_reply(void *context, uint32_t generation)
{
    struct runtime_state *s = context;
    (void)generation;
    uint8_t frame[8] = {0xff, 0x55, 1, s->core.current[3], 0xa1, 0xa1, 0, 0};
    uint16_t crc = crc16(frame + 2, 4);
    frame[6] = (uint8_t)(crc >> 8); frame[7] = (uint8_t)crc;
    return send_bytes(frame, 8);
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
            g1_reset_asic_gates();
            for (unsigned i = 0; i < 20u; ++i) write32(READY, 0u);
            write32(META_2C, read32(META_2C) + UINT32_C(0x10000));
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

static bool ready_snapshot(void *context)
{
    (void)context;
    return (read32(READY) & 1u) != 0;
}

static bool collect(void *context, uint8_t frame[ASYNC_RESULT_BYTES])
{
    struct runtime_state *s = context;
    frame[0] = 0xff; frame[1] = 0x55; frame[2] = 4;
    frame[3] = s->core.current[3];
    for (unsigned i = 0; i < 44; ++i) {
        uint32_t address = i == 0 ? NONCE_HI : i == 1 ? NONCE_LO : PROOF + 4u*(i-2u);
        put32(frame + 4u + 4u*i, read32(address));
    }
    for (unsigned i = 0; i < 4; ++i) frame[180+i] = s->telemetry[i];
    write32(READY, 0u);
    uint16_t crc = crc16(frame + 2, 182);
    frame[184] = (uint8_t)(crc >> 8); frame[185] = (uint8_t)crc;
    return true;
}

static bool send_result(void *context, const uint8_t frame[ASYNC_RESULT_BYTES])
{
    (void)context;
    return send_bytes(frame, ASYNC_RESULT_BYTES);
}

static void event(void *context, uint32_t generation, unsigned code)
{
    if (code == ASYNC_EVENT_ARM && generation > MAX_WORK_GENERATIONS) return;
    uint32_t base = code == ASYNC_EVENT_ARM ? 0x4dc10000u :
                    code == ASYNC_EVENT_RUN ? 0x4dc20000u :
                    code == ASYNC_EVENT_RESULT ? 0x4dc30000u :
                    code == ASYNC_EVENT_DONE ? 0x4dc40000u : 0x4dcf0000u;
    if (code == ASYNC_EVENT_RECEIVED) base = 0x4dc60000u;
    uint32_t word = base | (generation & 0xffffu);
    if (code == ASYNC_EVENT_ARM && generation >= 2u && generation <= 255u) {
        /* ARM(gen) is emitted by async_accept_ack(gen-1): the prior work
         * generation has completed, and stage_run(gen) has not yet run, so
         * watchdog_rescues still holds that prior generation's final count
         * (0..WATCHDOG_RESCUE_LIMIT). Ride it in reserved ARM bits 8..9 so the
         * host can attribute it after work/result handling; bits 10..15 stay
         * zero. The first ARM(1) (emitted by async_init, no prior work) is
         * left bit-identical to the frozen image. */
        word |= (uint32_t)((const struct runtime_state *)context)->watchdog_rescues << 8;
    }
    write32(RESULT_SLOT, word);
    if (code == ASYNC_EVENT_RESULT && generation >= 241u)
        write32(RESULT_SLOT, UINT32_C(0x4de10000) | (generation & 0xffffu));
}

/* Locate the earliest possible next work frame in the completed candidate.
 * The common no-prefix path leaves CRC checking to async_accept_work, avoiding
 * a second full-frame CRC on every valid work command. */
static unsigned next_work_prefix(const struct runtime_state *s)
{
    for (unsigned begin = 1; begin < ASYNC_WORK_BYTES; ++begin) {
        unsigned left = ASYNC_WORK_BYTES - begin;
        if (s->input[begin] != 0xffu ||
            (left >= 2u && s->input[begin + 1u] != 0x55u) ||
            (left >= 3u && s->input[begin + 2u] != 0u))
            continue;
        return begin;
    }
    return 0;
}

static void retain_work_prefix(struct runtime_state *s, unsigned begin)
{
    unsigned left = ASYNC_WORK_BYTES - begin;
    for (unsigned i = 0; i < left; ++i)
        s->input[i] = s->input[begin + i];
    s->input_count = (uint16_t)left;
    s->expected_length = left >= 3u ? ASYNC_WORK_BYTES : 0u;
    s->input_phase = (uint8_t)s->core.phase;
}

static void consume_byte(struct runtime_state *s, uint8_t byte)
{
    unsigned n = s->input_count;
    /* READY can advance RUNNING to ACK_PENDING between UART drain turns.
     * Never interpret an ACK as continuation of a prior work prefix. */
    if (n != 0u && s->input_phase != (uint8_t)s->core.phase) {
        s->input_count = s->expected_length = 0;
        n = 0;
    }
    if (n == 0 && byte != 0xff) return;
    if (n == 0) s->input_phase = (uint8_t)s->core.phase;
    if (n == 1 && byte != 0x55) {
        s->input_count = byte == 0xffu ? 1u : 0u;
        s->expected_length = 0;
        return;
    }
    if (n == 2) {
        if (byte == 0) s->expected_length = ASYNC_WORK_BYTES;
        else if (byte == 5) s->expected_length = ASYNC_ACK_BYTES;
        else {
            s->input_count = byte == 0xffu ? 1u : 0u;
            s->expected_length = 0;
            return;
        }
    }
    s->input[n] = byte;
    s->input_count = (uint16_t)(n + 1u);
    if (s->expected_length != 0 && s->input_count == s->expected_length) {
        if (s->expected_length == ASYNC_WORK_BYTES) {
            unsigned begin = 0;
            if (s->core.phase != ASYNC_ACK_PENDING && s->core.phase != ASYNC_FAULT)
                begin = next_work_prefix(s);
            /* Only a candidate containing a possible new frame needs the
             * extra CRC. Otherwise preserve the original core's validation. */
            if (begin != 0u &&
                crc16(s->input + 2, ASYNC_WORK_BYTES - 4) !=
                    ((uint16_t)s->input[258] << 8 | s->input[259])) {
                retain_work_prefix(s, begin);
                return;
            }
            if (s->core.generation < MAX_WORK_GENERATIONS) {
                /* At the complete replacement boundary, service an already
                 * ready old proof before staging work that overwrites it.
                 * The host must ACK and replay this unaccepted CMD00. */
                /* A low result goes directly to the unchanged work-admission
                 * path; avoid advancing the sparse progress watchdog here. */
                bool old_cycle_clear = s->core.phase != ASYNC_RUNNING ||
                                       (read32(READY) & 1u) == 0u ||
                                       async_capture_ready_once(&s->core);
                if (old_cycle_clear && s->core.phase != ASYNC_ACK_PENDING &&
                    s->core.phase != ASYNC_FAULT)
                    (void)async_accept_work(&s->core, s->core.generation + 1u, s->input);
            }
        }
        else
            (void)async_accept_ack(&s->core, s->input);
        s->input_count = s->expected_length = 0;
    }
}

/* A replacement CMD00 is 260 bytes, but the foreground drains only 64 bytes
 * before checking READY. Give a recognized partial work frame eight turns to
 * finish before collecting an old proof. The cap prevents a truncated frame
 * from indefinitely suppressing READY handling. This is an offline ordering
 * candidate; UART arrival timing on the target remains unmeasured. */
static bool defer_ready_for_partial_work(struct runtime_state *s)
{
    if (s->core.phase != ASYNC_RUNNING || s->expected_length != ASYNC_WORK_BYTES ||
        s->input_count < 3u) {
        s->partial_work_defer_turns = 0;
        return false;
    }
    if (s->partial_work_defer_turns >= 8u) return false;
    /* async_poll_once normally performs this check before READY. */
    if (!thermal_ok(s)) return false;
    ++s->partial_work_defer_turns;
    return true;
}

void seam_layout_entry_c(void)
{
    if (d_runtime_endpoint() != UINT32_C(0x5b95fcd3)) {
        write32(RESULT_SLOT, 0x4dcffffeu);
        return;
    }
    uint32_t *clear = (uint32_t *)&state;
    for (unsigned i = 0; i < sizeof(state)/sizeof(uint32_t); ++i) clear[i] = 0;
    state.timer3_saw_low_after_ack = true;
    state.thermal_hold = *(volatile const uint8_t *)(uintptr_t)0x6de4u != 0;
    struct async_ops ops;
    ops.context = &state;
    ops.stage_run = stage_run;
    ops.work_accept_reply = accept_reply;
    ops.ready = ready_once;
    ops.ready_snapshot = ready_snapshot;
    ops.collect = collect;
    ops.send = send_result;
    ops.thermal_ok = thermal_ok;
    ops.event = event;
    async_init(&state.core, &ops);
    for (uint32_t turn = 0; turn < MAX_TURNS; ++turn) {
        if (state.core.phase == ASYNC_FAULT) break;
        if ((turn & 63u) == 0u) service_core_mailbox(&state);
        if (state.core.phase == ASYNC_IDLE && state.core.generation == MAX_WORK_GENERATIONS) {
            gate_clocks();
            write32(RESULT_SLOT, 0x4dcffffbu);
            for (;;) __asm__ volatile("" : : : "memory");
        }
        if (state.core.phase != ASYNC_RUNNING && (turn & 0xffffu) == 0 && !thermal_ok(&state)) {
            write32(RESULT_SLOT, 0x4dcffffdu);
            break;
        }
        /* Drain a bounded UART burst before the asynchronous READY sample,
         * matching the original receive handler's FIFO-drain behavior. */
        for (unsigned rx = 0; rx < 64u; ++rx) {
            if (state.core.phase == ASYNC_FAULT) break;
            if ((read32(UART_STATUS) & RX_READY) == 0) break;
            consume_byte(&state, (uint8_t)read32(FIFO));
        }
        if (!defer_ready_for_partial_work(&state) &&
            state.core.phase == ASYNC_RUNNING && !async_poll_once(&state.core)) {
            if (state.watchdog_limit) {
                gate_clocks();
                write32(RESULT_SLOT, UINT32_C(0x4dd7fffd));
                for (;;) __asm__ volatile("" : : : "memory");
            }
            break;
        }
        if (!timer3_step(&state)) {
            if (state.core.generation != 0) gate_clocks();
            for (;;) __asm__ volatile("" : : : "memory");
        }
    }
    if (state.core.generation != 0) gate_clocks();
    write32(RESULT_SLOT, state.core.phase == ASYNC_FAULT ? 0x4dcffffdu : 0x4dcffffcu);
    for (;;) __asm__ volatile("" : : : "memory");
}
