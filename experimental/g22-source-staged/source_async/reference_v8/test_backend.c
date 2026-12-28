#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ASYNC_HOSTED 1
#include "async_runtime.c"

struct write_event { uint32_t address, value; };
static struct write_event writes[512];
static unsigned write_count, ready_reads, progress_reads, proof_reads, gated, resets;
static uint16_t sensor0_value = 0x1561, sensor1_value = 0x1566;
static uint32_t progress_value = 0x12345678u;
static uint32_t meta2c_value;
static uint32_t timer_pending, service_mask = 15, gpio = 0x10e00, timer_control, timer_ack;
static uint8_t timer_notice;

uint32_t d_runtime_endpoint(void) { return 0x5b95fcd3u; }
void g1_reset_asic_gates(void) {
    ++resets;
    assert(write_count < sizeof(writes)/sizeof(writes[0]));
    writes[write_count++] = (struct write_event){0xff000001u, 0u};
}
uint16_t async_host_sensor0(void) { return sensor0_value; }
uint16_t async_host_sensor1(void) { return sensor1_value; }
void async_host_gate_clocks(void) { ++gated; }
uint32_t async_host_read32(uint32_t address)
{
    if (address == UART_STATUS) return TX_READY;
    if (address == READY) { ++ready_reads; return 0; }
    if (address == PROGRESS) { ++progress_reads; return progress_value; }
    if (address == META_2C) return meta2c_value;
    if (address == TIMER_PENDING) return timer_pending;
    if (address == TIMER_SERVICE_MASK) return service_mask;
    if (address == GPIO_CONTROL) return gpio;
    if (address == NONCE_HI || address == NONCE_LO ||
        (address >= PROOF && address <= PROOF + 4u*41u)) {
        ++proof_reads;
        return address;
    }
    assert(0 && "unexpected MMIO read");
    return 0;
}
void async_host_write32(uint32_t address, uint32_t value)
{
    assert(write_count < sizeof(writes)/sizeof(writes[0]));
    writes[write_count++] = (struct write_event){address, value};
    if (address == TIMER_SERVICE_MASK) service_mask = value;
    if (address == TIMER_CONTROL) timer_control = value;
    if (address == TIMER_ACK) timer_ack = value;
    if (address == GPIO_CONTROL) gpio = value;
    if (address == META_2C) meta2c_value = value;
}
uint8_t async_host_read8(uint32_t address)
{
    assert(address == TIMER3_NOTICE);
    return timer_notice;
}
void async_host_write8(uint32_t address, uint8_t value)
{
    assert(address == TIMER3_NOTICE);
    timer_notice = value;
    assert(write_count < sizeof(writes)/sizeof(writes[0]));
    writes[write_count++] = (struct write_event){address, value};
}

static unsigned asic_writes(uint32_t *addresses)
{
    unsigned count = 0;
    for (unsigned i = 0; i < write_count; ++i)
        if ((writes[i].address & 0xffff0000u) == 0x41000000u)
            addresses[count++] = writes[i].address;
    return count;
}

int main(void)
{
    uint8_t work[ASYNC_WORK_BYTES];
    for (unsigned i = 0; i < sizeof(work); ++i) work[i] = (uint8_t)i;
    work[3] = 0;
    uint32_t addresses[150];
    memset(&state, 0, sizeof(state));
    assert(thermal_ok(&state) && !gated);
    assert(stage_run(&state, work));
    assert(ready_reads == 1 && progress_reads == 1);
    assert(asic_writes(addresses) == 65);
    assert(addresses[0] == 0x41000090u && addresses[1] == 0x41000094u &&
           addresses[2] == 0x41000028u && addresses[3] == 0x4100002cu);
    for (unsigned i = 0; i < 59; ++i) assert(addresses[4+i] == 0x410002e8u-4u*i);
    assert(addresses[63] == 0x410002ecu && addresses[64] == RUN);
    assert(stage_run(&state, work)); /* Stock-like replacement: no extra READY-low gate. */
    assert(ready_reads == 1 && progress_reads == 2);
    assert(asic_writes(addresses) == 130);
    state.core.current[3] = 0;
    uint8_t frame[ASYNC_RESULT_BYTES];
    assert(collect(&state, frame));
    assert(proof_reads == 44 && frame[0] == 0xff && frame[1] == 0x55 && frame[2] == 4);
    assert(frame[180] == 0x15 && frame[181] == 0x61);
    assert(crc16(frame + 2, 182) == ((uint16_t)frame[184] << 8 | frame[185]));
    assert(writes[write_count-1].address == READY && writes[write_count-1].value == 0);
    memset(&state, 0, sizeof(state));
    write_count = ready_reads = progress_reads = proof_reads = 0;
    struct async_ops ops = {&state, stage_run, accept_reply, ready_once,
                            collect, send_result, thermal_ok, event};
    async_init(&state.core, &ops);
    work[0] = 0xff; work[1] = 0x55; work[2] = work[3] = 0;
    uint16_t input_crc = crc16(work+2, ASYNC_WORK_BYTES-4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    for (unsigned i = 0; i < sizeof(work); ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_RUNNING && state.core.generation == 1);
    work[10] ^= 0x5a;
    input_crc = crc16(work+2, ASYNC_WORK_BYTES-4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    for (unsigned i = 0; i < sizeof(work); ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_RUNNING && state.core.generation == 2);
    assert(state.core.has_previous && state.core.replacement_unfenced);
    sensor1_value = 0x1951;
    state.thermal_counter = THERMAL_SAMPLE_INTERVAL-1u;
    assert(!thermal_ok(&state) && gated == 1);
    unsigned before = write_count;
    event(&state, 241u, ASYNC_EVENT_ARM);
    assert(write_count == before); /* Bounded240 must not advertise ARM241. */
    state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
    state.progress_last = progress_value;
    state.progress_samples = 0;
    state.progress_changed = false;
    bool is_ready;
    unsigned prior_progress_reads = progress_reads;
    assert(ready_once(&state, &is_ready) && !is_ready);
    assert(progress_reads == prior_progress_reads+1 && state.progress_samples == 1 &&
           !state.progress_changed);
    progress_value++;
    state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
    assert(ready_once(&state, &is_ready) && !is_ready);
    assert(state.progress_samples == 2 && state.progress_changed);
    state.timer3_saw_low_after_ack = true;
    timer_pending = TIMER3_BIT;
    write_count = 0;
    assert(timer3_step(&state));
    assert(state.timer3_events == 1 && state.timer3_gap_remaining == TIMER3_MIN_EVENT_GAP);
    assert(timer_ack == 8 && service_mask == 15 && timer_notice == 0 && timer_control == 3);
    assert((gpio & GPIO_SELECTOR3_BIT) == 0);
    assert((writes[write_count-1].value & 0xffff0000u) == 0x4dd60000u);
    const uint32_t ordered[] = {TIMER_SERVICE_MASK, TIMER_ACK, TIMER3_NOTICE,
                                TIMER_SERVICE_MASK, TIMER3_NOTICE, TIMER_CONTROL,
                                TIMER_CONTROL, GPIO_CONTROL};
    for (unsigned i = 0; i < 8; ++i) assert(writes[i].address == ordered[i]);
    for (unsigned i = 0; i < TIMER3_MIN_EVENT_GAP/TIMER3_CHUNK-1; ++i)
        assert(timer3_step(&state));
    assert(!timer3_step(&state));
    assert(state.timer3_events == 1 && writes[write_count-1].value == 0x4dd4fffcu);
    state.timer3_events = 0; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true; gpio = 0x10e00;
    assert(timer3_step(&state));
    timer_pending = 0;
    assert(timer3_step(&state));
    timer_pending = TIMER3_BIT;
    for (unsigned i = 0; i < TIMER3_MIN_EVENT_GAP/TIMER3_CHUNK-2; ++i)
        assert(timer3_step(&state));
    assert(timer3_step(&state) && state.timer3_events == 2);
    state.timer3_events = 255; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 256);
    uint32_t marker = writes[write_count-1].value;
    assert(((marker >> 6) & 0x300u) + (marker & 0xffu) == 256u);
    state.timer3_events = 1022; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 1023);
    marker = writes[write_count-1].value;
    assert((marker & 0xffff0000u) == 0x4dd60000u &&
           ((marker >> 6) & 0x300u) + (marker & 0xffu) == 1023u);
    state.timer3_gap_remaining = 0; state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 1024);
    marker = writes[write_count-1].value;
    assert((marker & 0xff000000u) == 0x4e000000u &&
           ((marker >> 22) & 3u) == 2u && ((marker >> 20) & 3u) == ASYNC_RUNNING &&
           ((marker >> 12) & 0x7fu) == 2u && (marker & 0xfffu) == 1024u);
    state.core.generation = 64u;
    state.timer3_events = 1100u; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state));
    marker = writes[write_count-1].value;
    assert(((marker >> 12) & 0x7fu) == 64u && (marker & 0xfffu) == 1101u);
    state.core.generation = 240u;
    state.timer3_events = 2048u; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 2049u);
    marker = writes[write_count-1].value;
    assert((marker >> 24) == 0x50u && ((marker >> 12) & 0xffu) == 240u &&
           (marker & 0xfffu) == 2049u);
    state.timer3_events = 4095u; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 4096u);
    marker = writes[write_count-1].value;
    assert((marker >> 24) == 0x51u && ((marker >> 12) & 0xffu) == 240u &&
           (marker & 0xfffu) == 0u);
    state.timer3_events = 8191u; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(timer3_step(&state) && state.timer3_events == 8192u);
    marker = writes[write_count-1].value;
    assert((marker >> 24) == 0x52u && ((marker >> 12) & 0xffu) == 240u &&
           (marker & 0xfffu) == 0u);
    state.timer3_events = TIMER3_MAX_EVENTS;
    state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true;
    assert(!timer3_step(&state) && writes[write_count-1].value == 0x4dd4fffdu);
    /* Flat-sample rescue uses the original transaction order, no new READY
     * read, and a bounded three-rescue cap for each work generation. */
    memset(&state, 0, sizeof(state));
    state.core.phase = ASYNC_RUNNING; state.core.generation = 1;
    state.progress_last = progress_value;
    meta2c_value = 0x12340000u;
    write_count = resets = 0;
    for (unsigned sample=0; sample<6u; ++sample) {
        state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
        assert(ready_once(&state, &is_ready) && !is_ready);
    }
    assert(resets == 1u && state.watchdog_rescues == 1u && write_count == 24u);
    assert(writes[0].address == 0xff000001u);
    for (unsigned i=1; i<=20u; ++i)
        assert(writes[i].address == READY && writes[i].value == 0u);
    assert(writes[21].address == META_2C && writes[21].value == 0x12350000u);
    assert(writes[22].address == RUN && writes[22].value == 1u);
    assert(writes[23].address == RESULT_SLOT && writes[23].value == 0x4dd70101u);
    progress_value++;
    state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
    assert(ready_once(&state, &is_ready) && state.watchdog_equal_samples == 0u);
    state.core.generation = 240u;
    state.watchdog_rescues = 0u; state.progress_last = progress_value;
    write_count = resets = 0;
    for (unsigned sample=0; sample<6u; ++sample) {
        state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
        assert(ready_once(&state, &is_ready));
    }
    assert((writes[write_count-1].value & 0xff000000u) == 0x50000000u);
    assert(((writes[write_count-1].value >> 20) & 3u) == 3u);
    assert(((writes[write_count-1].value >> 12) & 0xffu) == 240u);
    for (unsigned rescue=2; rescue<=3u; ++rescue) {
        for (unsigned sample=0; sample<6u; ++sample) {
            state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
            assert(ready_once(&state, &is_ready));
        }
        assert(state.watchdog_rescues == rescue);
    }
    for (unsigned sample=0; sample<5u; ++sample) {
        state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
        assert(ready_once(&state, &is_ready));
    }
    state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL-1u;
    assert(!ready_once(&state, &is_ready) && state.watchdog_limit && resets == 3u);
    printf("PASS async backend, 240-work bound, 8192-event cap, hour markers and watchdog guards\n");
    return 0;
}
