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
static uint32_t ready_value;
static uint32_t ready_sequence[2];
static unsigned ready_sequence_count, ready_sequence_index;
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
    if (address == READY) {
        ++ready_reads;
        if (ready_sequence_index < ready_sequence_count)
            return ready_sequence[ready_sequence_index++];
        return ready_value;
    }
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
                            ready_snapshot, collect, send_result, thermal_ok, event};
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
    /* ---- Rescue-receipt encoding (event() ARM path) -------------------
     * The receipt rides the reserved ARM word bits 8..9. For generation >= 2
     * (the first ARM the host reads after a completed generation, emitted by
     * async_accept_ack(N) before stage_run(N+1) resets the counter), the ARM
     * word carries that just-completed generation's final watchdog_rescues
     * count (0..3). ARM(1) is unchanged (bit-identical to the frozen image).
     * Non-ARM events never encode rescues. */
    memset(&state, 0, sizeof(state));
    state.core.generation = 2;
    /* Zero rescues: ARM(N) == 0x4dc10000 | N (identical to frozen image). */
    state.watchdog_rescues = 0u;
    write_count = 0;
    event(&state, 241u, ASYNC_EVENT_ARM); /* dropped: generation > 240 */
    assert(write_count == 0u);
    event(&state, 5u, ASYNC_EVENT_ARM);
    assert(write_count == 1u && writes[0].address == RESULT_SLOT &&
           writes[0].value == (0x4dc10000u | 5u));
    /* One rescue: ARM(N) == 0x4dc10000 | N | (1 << 8). */
    state.watchdog_rescues = 1u;
    write_count = 0;
    event(&state, 5u, ASYNC_EVENT_ARM);
    assert(write_count == 1u && writes[0].value == (0x4dc10000u | 5u | (1u << 8)));
    /* Three rescues: ARM(N) == 0x4dc10000 | N | (3 << 8). */
    state.watchdog_rescues = 3u;
    write_count = 0;
    event(&state, 5u, ASYNC_EVENT_ARM);
    assert(write_count == 1u && writes[0].value == (0x4dc10000u | 5u | (3u << 8)));
    /* ARM(1) is unchanged even with rescues set (host's first arm stays clean). */
    state.watchdog_rescues = 3u;
    write_count = 0;
    event(&state, 1u, ASYNC_EVENT_ARM);
    assert(write_count == 1u && writes[0].value == (0x4dc10000u | 1u));
    /* Field separation across the full accepted range: rescues (bits 8..9) and
     * generation (bits 0..7) are independent, reserved bits 10..15 stay zero. */
    for (uint32_t gen = 1u; gen <= 240u; ++gen) {
        for (unsigned r = 0u; r <= 3u; ++r) {
            state.watchdog_rescues = (uint8_t)r;
            write_count = 0;
            event(&state, gen, ASYNC_EVENT_ARM);
            uint32_t word = writes[0].value;
            uint32_t expected = (0x4dc10000u | gen);
            if (gen >= 2u) expected |= (uint32_t)r << 8;
            assert(writes[0].address == RESULT_SLOT && word == expected);
            assert(((word >> 10) & 0x3fu) == 0u);
        }
    }
    /* Non-ARM events (RUN/RESULT/DONE/RECEIVED) never encode rescues. */
    state.watchdog_rescues = 3u;
    write_count = 0;
    event(&state, 5u, ASYNC_EVENT_RUN);
    event(&state, 5u, ASYNC_EVENT_RESULT);
    event(&state, 5u, ASYNC_EVENT_DONE);
    event(&state, 5u, ASYNC_EVENT_RECEIVED);
    assert(write_count == 4u &&
           writes[0].value == (0x4dc20000u | 5u) &&
           writes[1].value == (0x4dc30000u | 5u) &&
           writes[2].value == (0x4dc40000u | 5u) &&
           writes[3].value == (0x4dc60000u | 5u));
    /* Transient-overwrite property: the ARM receipt is a one-word witness; the
     * next event (RECEIVED when the host dispatches the following work)
     * replaces it. The host must read the ARM word before that overwrite; the
     * receipt is the last ARM write immediately before it. */
    state.watchdog_rescues = 2u;
    write_count = 0;
    event(&state, 6u, ASYNC_EVENT_ARM);
    assert(writes[0].value == (0x4dc10000u | 6u | (2u << 8)));
    event(&state, 6u, ASYNC_EVENT_RECEIVED);
    assert(write_count == 2u && writes[1].value == (0x4dc60000u | 6u));
    /* If old READY is low at completion, admit the distinct replacement. */
    memset(&state, 0, sizeof(state));
    write_count = ready_reads = progress_reads = proof_reads = gated = resets = 0;
    sensor1_value = 0x1566;
    ready_value = 0;
    async_init(&state.core, &ops);
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.generation == 1 && state.core.phase == ASYNC_RUNNING);
    state.ready_low_turns = PROGRESS_SAMPLE_INTERVAL - 1u;
    work[10] ^= 0x37;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    ready_value = 0;
    for (unsigned offset = 0; offset < ASYNC_WORK_BYTES; offset += 64u) {
        unsigned end = offset + 64u;
        if (end > ASYNC_WORK_BYTES) end = ASYNC_WORK_BYTES;
        for (unsigned i = offset; i < end; ++i) consume_byte(&state, work[i]);
        bool defer = defer_ready_for_partial_work(&state);
        if (end < ASYNC_WORK_BYTES) assert(defer);
        else assert(!defer);
        assert(state.core.phase == ASYNC_RUNNING);
        assert(state.core.generation == (end == ASYNC_WORK_BYTES ? 2u : 1u));
    }
    assert(proof_reads == 0 && gated == 0 && resets == 0u);
    assert(progress_reads == 2u); /* No boundary watchdog sample/rescue. */
    assert(ready_reads == 3u); /* Initial gate, boundary, post-validation recheck. */
    /* If old READY is high when CMD00 completes, publish the old result and
     * reject this first copy. After its ACK, the same CMD00 can be replayed. */
    memset(&state, 0, sizeof(state));
    write_count = ready_reads = progress_reads = proof_reads = gated = resets = 0;
    async_init(&state.core, &ops);
    work[10] ^= 0x37;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.generation == 1 && state.core.phase == ASYNC_RUNNING);
    work[10] ^= 0x37;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    ready_value = 1;
    for (unsigned offset = 0; offset < ASYNC_WORK_BYTES; offset += 64u) {
        unsigned end = offset + 64u;
        if (end > ASYNC_WORK_BYTES) end = ASYNC_WORK_BYTES;
        for (unsigned i = offset; i < end; ++i) consume_byte(&state, work[i]);
        if (end < ASYNC_WORK_BYTES) assert(defer_ready_for_partial_work(&state));
    }
    assert(state.core.generation == 1 && state.core.phase == ASYNC_ACK_PENDING);
    assert(proof_reads == 44 && state.input_count == 0);
    unsigned tx_before_ack = 0;
    for (unsigned i = 0; i < write_count; ++i)
        if (writes[i].address == FIFO) ++tx_before_ack;
    assert(tx_before_ack == ASYNC_RESULT_BYTES + 2u*ASYNC_ACK_BYTES); /* Gen1 CMD03/CMD01 only. */
    const uint8_t ack[ASYNC_ACK_BYTES] = {0xff,0x55,5,0,0xa5,0xa5,0xbb,0x81};
    for (unsigned i = 0; i < ASYNC_ACK_BYTES; ++i) consume_byte(&state, ack[i]);
    assert(state.core.phase == ASYNC_IDLE && state.core.generation == 1);
    ready_value = 0;
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_RUNNING && state.core.generation == 2);
    assert(!defer_ready_for_partial_work(&state));
    assert(proof_reads == 44 && gated == 0);
    /* READY can rise after the complete-frame snapshot but before the core
     * replaces its work identity. The second pure snapshot captures the old
     * proof, with no new work staging or generation mutation. */
    memset(&state, 0, sizeof(state));
    write_count = ready_reads = progress_reads = proof_reads = gated = resets = 0;
    ready_value = 0;
    ready_sequence_count = ready_sequence_index = 0;
    async_init(&state.core, &ops);
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_RUNNING && state.core.generation == 1);
    uint8_t old_work[ASYNC_WORK_BYTES];
    memcpy(old_work, state.core.current, sizeof(old_work));
    work[10] ^= 0x21;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    unsigned before_replacement = write_count;
    ready_sequence[0] = 0u;
    ready_sequence[1] = 1u;
    ready_sequence_count = 2u;
    ready_sequence_index = 0u;
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(ready_sequence_index == 2u && ready_reads == 3u &&
           state.core.phase == ASYNC_ACK_PENDING);
    assert(state.core.generation == 1u && proof_reads == 44u &&
           memcmp(state.core.current, old_work, sizeof(old_work)) == 0);
    for (unsigned i = before_replacement; i < write_count; ++i)
        assert(writes[i].address != RUN && writes[i].address != 0x41000090u &&
               writes[i].address != 0x410002ecu);
    assert(!state.core.has_previous && !state.core.replacement_unfenced);
    ready_sequence_count = ready_sequence_index = 0u;
    for (unsigned i = 0; i < ASYNC_ACK_BYTES; ++i) consume_byte(&state, ack[i]);
    assert(state.core.phase == ASYNC_IDLE && state.core.generation == 1u);
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_RUNNING && state.core.generation == 2u);
    /* Truncated frames have a finite arbitration window. */
    state.expected_length = ASYNC_WORK_BYTES; state.input_count = 64u;
    for (unsigned i = 0; i < 8u; ++i) assert(defer_ready_for_partial_work(&state));
    assert(!defer_ready_for_partial_work(&state));
    state.input_count = state.expected_length = 0;
    assert(!defer_ready_for_partial_work(&state) && state.partial_work_defer_turns == 0u);
    /* Thermal guard remains active on each deferred turn. */
    state.expected_length = ASYNC_WORK_BYTES; state.input_count = 64u;
    state.thermal_counter = THERMAL_SAMPLE_INTERVAL - 1u;
    sensor1_value = 0x1951;
    assert(!defer_ready_for_partial_work(&state) && gated == 1u);
    ready_value = 0;
    /* READY-low work admission still runs the core thermal guard. */
    memset(&state, 0, sizeof(state));
    write_count = gated = 0;
    sensor1_value = 0x1566;
    async_init(&state.core, &ops);
    work[10] ^= 0x37;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.generation == 1 && state.core.phase == ASYNC_RUNNING);
    work[10] ^= 0x37;
    input_crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(input_crc >> 8); work[259] = (uint8_t)input_crc;
    sensor1_value = 0x1951;
    state.thermal_counter = THERMAL_SAMPLE_INTERVAL - 1u;
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) consume_byte(&state, work[i]);
    assert(state.core.phase == ASYNC_FAULT && gated == 1u);
    printf("PASS async backend, bounded partial-work fence, and old-proof preservation/replay model\n");
    return 0;
}
