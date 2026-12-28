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
static uint32_t mailbox_command;
static unsigned regulator_reads;
static bool regulator_read_ok = true;
static uint8_t regulator_low = 0x24, regulator_high = 0x04;

uint8_t g1_regulator_read(uint8_t address, uint8_t command, uint32_t data, uint8_t count)
{
    (void)data;
    assert(address == 0xc0u && command == 0x8bu && count == 2u);
    ++regulator_reads;
    if (!regulator_read_ok) return 0;
    state.mailbox_word[0] = regulator_low;
    state.mailbox_word[1] = regulator_high;
    return 1;
}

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
    if (address == MAILBOX_COMMAND) return mailbox_command;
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
    if (address == MAILBOX_COMMAND) mailbox_command = value;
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

/* Deliberately seed the prior modeled generation as idle, then execute the
 * exact source callbacks and core for twelve distinct 239..250 challenges. */
int main(void)
{
    memset(&state, 0, sizeof(state));
    struct async_ops ops = {&state, stage_run, accept_reply, ready_once,
                            ready_snapshot, collect, send_result, thermal_ok, event};
    async_init(&state.core, &ops);
    state.core.generation = 238u;
    state.core.phase = ASYNC_IDLE;
    uint32_t first_addresses[80] = {0};
    unsigned first_address_count = 0;
    unsigned total_results = 0;
    for (uint32_t gen = 239u; gen <= 250u; ++gen) {
        uint8_t work[ASYNC_WORK_BYTES] = {0};
        work[0] = 0xff; work[1] = 0x55;
        work[10] = (uint8_t)gen; work[11] = (uint8_t)(gen >> 8);
        work[12] = (uint8_t)(gen ^ 0x5au);
        uint16_t crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
        work[258] = (uint8_t)(crc >> 8); work[259] = (uint8_t)crc;
        write_count = ready_reads = proof_reads = 0;
        ready_value = 0;
        assert(async_accept_work(&state.core, gen, work));
        assert(state.core.phase == ASYNC_RUNNING && state.core.generation == gen);
        assert(memcmp(state.core.current, work, sizeof(work)) == 0);
        uint32_t addresses[80] = {0};
        unsigned count = asic_writes(addresses);
        assert(count > 60u && count < 80u);
        if (gen == 239u) {
            first_address_count = count;
            memcpy(first_addresses, addresses, count * sizeof(addresses[0]));
        } else {
            assert(count == first_address_count);
            assert(memcmp(first_addresses, addresses, count * sizeof(addresses[0])) == 0);
        }
        assert(writes[write_count - 1u].address == RESULT_SLOT &&
               writes[write_count - 1u].value == (0x4dc20000u | gen));
        unsigned challenge_stores = 0;
        uint32_t challenge_word = ((uint32_t)work[10] << 24) |
                                  ((uint32_t)work[11] << 16) |
                                  ((uint32_t)work[12] << 8) | work[13];
        for (unsigned i = 0; i < write_count; ++i)
            if (writes[i].address == 0x410002e4u) {
                assert(writes[i].value == challenge_word);
                ++challenge_stores;
            }
        assert(challenge_stores == 1u);
        ready_value = 1;
        assert(async_poll_once(&state.core));
        assert(state.core.phase == ASYNC_ACK_PENDING && proof_reads == 44u);
        assert(writes[write_count - 1u].address == RESULT_SLOT);
        assert(writes[write_count - 1u].value ==
               ((gen <= 240u ? 0x4dc30000u : 0x4de10000u) | gen));
        /* A Timer3 event can occur immediately after RESULT publication and
         * before Linux reads the ACK gate. Its hardware service is unchanged;
         * only the lossy diagnostic word is suppressed for generation 241+. */
        unsigned timer_begin = write_count;
        unsigned old_events = state.timer3_events;
        state.timer3_gap_remaining = 0u;
        state.timer3_saw_low_after_ack = true;
        timer_pending = TIMER3_BIT;
        assert(timer3_step(&state));
        timer_pending = 0u;
        assert(state.timer3_events == old_events + 1u);
        assert(timer_ack == TIMER3_BIT && timer_control == 3u);
        unsigned timer_result_stores = 0u;
        for (unsigned i = timer_begin; i < write_count; ++i)
            if (writes[i].address == RESULT_SLOT) ++timer_result_stores;
        assert(timer_result_stores == (gen <= 240u ? 1u : 0u));
        if (gen >= 241u) {
            unsigned last_result = 0u;
            for (unsigned i = 0; i < write_count; ++i)
                if (writes[i].address == RESULT_SLOT) last_result = i;
            assert(writes[last_result].value == (0x4de10000u | gen));
        }
        unsigned fifo_count = 0;
        uint8_t proof_frame[ASYNC_RESULT_BYTES] = {0};
        for (unsigned i = 0; i < write_count; ++i)
            if (writes[i].address == FIFO) {
                if (fifo_count >= 16u)
                    proof_frame[fifo_count - 16u] = (uint8_t)writes[i].value;
                ++fifo_count;
            }
        assert(fifo_count == 8u + 8u + ASYNC_RESULT_BYTES);
        assert(proof_frame[0] == 0xffu && proof_frame[1] == 0x55u &&
               proof_frame[2] == 4u && proof_frame[3] == work[3]);
        assert(proof_frame[4] == 0x41u && proof_frame[5] == 0x00u &&
               proof_frame[6] == 0x00u && proof_frame[7] == 0x8cu);
        uint16_t result_crc = crc16(proof_frame + 2u, 182u);
        assert(proof_frame[184] == (uint8_t)(result_crc >> 8) &&
               proof_frame[185] == (uint8_t)result_crc);
        ++total_results;
        unsigned before = write_count;
        assert(!async_poll_once(&state.core) && write_count == before);
        uint8_t bad_ack[ASYNC_ACK_BYTES] = {0xff,0x55,5,0,0xa5,0xa5,0xbb,0x80};
        assert(!async_accept_ack(&state.core, bad_ack));
        assert(state.core.phase == ASYNC_ACK_PENDING && write_count == before);
        const uint8_t ack[ASYNC_ACK_BYTES] = {0xff,0x55,5,0,0xa5,0xa5,0xbb,0x81};
        assert(async_accept_ack(&state.core, ack));
        assert(state.core.phase == ASYNC_IDLE && state.core.generation == gen);
        ready_value = 0;
        printf("generation=%u challenge=%02x%02x asic_writes=%u proof_fifo=186 ack_pending=%08x wrong_ack=rejected\n",
               gen, work[10], work[11], count,
               (gen <= 240u ? 0x4dc30000u : 0x4de10000u) | gen);
    }
    assert(total_results == 12u && state.core.generation == 250u);
    assert(state.core.phase == ASYNC_IDLE);
    /* The diagnostic suppression must not hide Timer3 terminal faults. */
    state.core.phase = ASYNC_ACK_PENDING;
    state.timer3_gap_remaining = 0u;
    state.timer3_saw_low_after_ack = false;
    timer_pending = TIMER3_BIT;
    write_count = 0u;
    assert(!timer3_step(&state));
    assert(write_count == 1u && writes[0].address == RESULT_SLOT &&
           writes[0].value == 0x4dd4fffcu);
    state.timer3_saw_low_after_ack = true;
    state.timer3_events = TIMER3_MAX_EVENTS;
    write_count = 0u;
    assert(!timer3_step(&state));
    assert(write_count == 1u && writes[0].address == RESULT_SLOT &&
           writes[0].value == 0x4dd4fffdu);
    puts("PASS generations 239..250: distinct work, identical ASIC address order, one proof and one valid ACK each");
    return 0;
}
