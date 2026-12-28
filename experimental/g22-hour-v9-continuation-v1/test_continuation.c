#ifdef RV32_QEMU
#include <stddef.h>
#include <stdint.h>

static _Noreturn void qemu_exit(unsigned status)
{
    register unsigned result __asm__("a0") = status;
    register unsigned syscall __asm__("a7") = 93;
    __asm__ volatile("ecall" : : "r"(result), "r"(syscall) : "memory");
    __builtin_unreachable();
}

#define assert(test) do { if (!(test)) qemu_exit((__LINE__ % 254u) + 1u); } while (0)
#define puts(text) ((void)(text))

static void *memset(void *dest, int value, size_t size)
{
    unsigned char *bytes = dest;
    for (size_t i = 0; i < size; ++i) bytes[i] = (unsigned char)value;
    return dest;
}

static void *memcpy(void *dest, const void *src, size_t size)
{
    unsigned char *out = dest;
    const unsigned char *in = src;
    for (size_t i = 0; i < size; ++i) out[i] = in[i];
    return dest;
}
#else
#include <assert.h>
#include <stdio.h>
#include <string.h>
#endif

#define ASYNC_HOSTED 1
#include "async_runtime.c"

static uint32_t witness, proof_tag, timer_pending;
static uint8_t tx[4096];
static unsigned tx_count, run_count, proof_reads, clears, gates;
static bool ready, tx_disabled;
static uint16_t sensor1_value = 0x1566;

uint32_t d_runtime_endpoint(void) { return 0x5b95fcd3u; }
void g1_reset_asic_gates(void) { }
uint16_t async_host_sensor0(void) { return 0x1561; }
uint16_t async_host_sensor1(void) { return sensor1_value; }
void async_host_gate_clocks(void) { ++gates; }

uint32_t async_host_read32(uint32_t address)
{
#ifdef TRACE_FIRST
    if ((address & 0xffff0000u) == 0x41000000u)
        printf("R %08x\n", address);
#endif

    if (address == UART_STATUS) return tx_disabled ? 0 : TX_READY;
    if (address == READY) return ready;
    if (address == PROGRESS || address == META_2C || address == GPIO_CONTROL) return 0;
    if (address == TIMER_PENDING) return timer_pending;
    if (address == TIMER_SERVICE_MASK) return 15;
    if (address == NONCE_HI || address == NONCE_LO ||
        (address >= PROOF && address <= PROOF + 41u * 4u)) {
        ++proof_reads;
        return address ^ proof_tag;
    }
    assert(0 && "unexpected mocked read");
    return 0;
}

void async_host_write32(uint32_t address, uint32_t value)
{
#ifdef TRACE_FIRST
    if ((address & 0xffff0000u) == 0x41000000u || address == FIFO)
        printf("W %08x %08x\n", address, value);
#endif
    if (address == RESULT_SLOT) witness = value;
    if (address == RUN) ++run_count;
    if (address == READY && value == 0) { ++clears; ready = false; }
    if (address == FIFO) {
        assert(tx_count < sizeof(tx));
        tx[tx_count++] = (uint8_t)value;
    }
}

uint8_t async_host_read8(uint32_t address)
{
    assert(address == TIMER3_NOTICE);
    return 0;
}

void async_host_write8(uint32_t address, uint8_t value)
{
    assert(address == TIMER3_NOTICE);
    (void)value;
}

static void input(const uint8_t *frame, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) consume_byte(&state, frame[i]);
}

static void make_work(uint8_t work[ASYNC_WORK_BYTES], uint8_t id)
{
    memset(work, id, ASYNC_WORK_BYTES);
    work[0] = 0xff;
    work[1] = 0x55;
    work[2] = work[3] = 0;
    uint16_t crc = crc16(work + 2, ASYNC_WORK_BYTES - 4);
    work[258] = (uint8_t)(crc >> 8);
    work[259] = (uint8_t)crc;
}

static void check_frame(unsigned start, unsigned length, uint8_t command)
{
    assert(tx_count == start + length);
    const uint8_t *frame = tx + start;
    assert(frame[0] == 0xff && frame[1] == 0x55 && frame[2] == command && frame[3] == 0);
    assert(crc16(frame + 2, length - 4) ==
           ((uint16_t)frame[length - 2] << 8 | frame[length - 1]));
}

static void start(void)
{
    memset(&state, 0, sizeof(state));
    state.timer3_saw_low_after_ack = true;
    ready = tx_disabled = false;
    sensor1_value = 0x1566;
    proof_reads = clears = run_count = tx_count = gates = timer_pending = 0;
    const struct async_ops ops = {&state, stage_run, accept_reply, ready_once,
                                  collect, send_result, thermal_ok, event};
    async_init(&state.core, &ops);
#ifdef TRACE_BASELINE
    assert(witness == 0x4dc10001u);
#else
    assert(witness == 0x4dca0100u);
#endif
}

static void result(uint32_t tag, bool sent)
{
    unsigned start = tx_count;
    unsigned reads = proof_reads;
    unsigned cleared = clears;
    proof_tag = tag;
    ready = true;
    assert(async_poll_once(&state.core));
    assert(proof_reads == reads + 44 && clears == cleared + 1);
    if (sent) {
        check_frame(start, 186, 4);
        assert(state.core.phase == ASYNC_ACK_PENDING);
    } else {
        assert(tx_count == start && state.core.phase == ASYNC_RUNNING);
    }
}

#ifdef TRACE_FIRST
int main(void)
{
    const uint8_t ack[8] = {0xff, 0x55, 5, 0, 0xa5, 0xa5, 0xbb, 0x81};
    uint8_t work[260];
    make_work(work, 0x12);
    start();
    input(work, sizeof(work));
    result(1, true);
    unsigned prior = tx_count;
    input(ack, sizeof(ack));
    assert(run_count == 1 && tx_count == prior);
#ifdef TRACE_BASELINE
    assert(state.core.phase == ASYNC_IDLE);
#else
    assert(state.core.phase == ASYNC_RUNNING && witness == 0x4dca0101u);
#endif
    return 0;
}
#else
int main(void)
{
    const uint8_t ack[8] = {0xff, 0x55, 5, 0, 0xa5, 0xa5, 0xbb, 0x81};
    uint8_t work[260], replace_work[260], corrupt[260];
    make_work(work, 0x12);
    make_work(replace_work, 0x13);
    memcpy(corrupt, replace_work, sizeof(corrupt));
    corrupt[25] ^= 1;
    start();
    input(work, sizeof(work));
    assert(run_count == 1 && state.core.generation == 1 && state.core.phase == ASYNC_RUNNING);
    assert(tx_count > 8 && tx[2] == 3);
    check_frame(tx_count - 8, 8, 1);
    assert(tx[tx_count - 4] == 0xa1 && tx[tx_count - 3] == 0xa1);

    result(1, true);
    unsigned before_busy = tx_count;
    input(corrupt, sizeof(corrupt));
    assert(tx_count == before_busy);
    input(replace_work, sizeof(replace_work));
    check_frame(before_busy, 8, 1);
    assert(tx[before_busy + 4] == 0xb2 && tx[before_busy + 5] == 0xb2);
    assert(run_count == 1 && state.core.generation == 1 && state.core.phase == ASYNC_ACK_PENDING);

    for (unsigned bit = 0; bit < 64; ++bit) {
        uint8_t wrong[8];
        memcpy(wrong, ack, sizeof(wrong));
        wrong[bit / 8] ^= 1u << (bit % 8);
        assert(!async_accept_ack(&state.core, wrong));
    }
    input(ack, sizeof(ack));
    assert(witness == 0x4dca0101u && state.core.phase == ASYNC_RUNNING);
    assert(!async_accept_ack(&state.core, ack));
    timer_pending = TIMER3_BIT;
    assert(timer3_step(&state) && state.timer3_events == 1 && witness == 0x4dca0101u);
    timer_pending = 0;
    assert(timer3_step(&state));

    state.telemetry[0] ^= 1;
    result(1, false);
    assert(state.core.result_count == 1 && witness == 0x4dca0101u);
    for (uint32_t i = 2; i <= 4; ++i) {
        result(i, true);
        input(ack, sizeof(ack));
        assert(witness == (i < 4 ? 0x4dca0100u + i : 0x4dc10002u));
        assert(state.core.phase == (i < 4 ? ASYNC_RUNNING : ASYNC_IDLE));
        assert(run_count == 1 && state.core.generation == 1);
    }
    unsigned replace_start = tx_count;
    input(replace_work, sizeof(replace_work));
    assert(tx[replace_start + 2] == 3);
    check_frame(tx_count - 8, 8, 1);
    assert(run_count == 2 && state.core.generation == 2 && state.core.result_count == 0);
    result(1, true);
    input(ack, sizeof(ack));
    assert(witness == 0x4dca0201u);
    for (unsigned i = 1; i < ASYNC_DUPLICATE_LIMIT; ++i) result(1, false);
    ready = true;
    assert(!async_poll_once(&state.core) && state.core.phase == ASYNC_FAULT);

    start();
    input(work, sizeof(work));
    result(1, true);
    tx_disabled = true;
    input(replace_work, sizeof(replace_work));
    assert(state.core.phase == ASYNC_FAULT && run_count == 1 && witness == 0x4dcf0001u);

    start();
    input(work, sizeof(work));
    result(1, true);
    input(ack, sizeof(ack));
    for (unsigned turn = 0; turn < PROGRESS_SAMPLE_INTERVAL * WATCHDOG_EQUAL_LIMIT; ++turn)
        assert(async_poll_once(&state.core));
    assert(state.watchdog_rescues == 1 && run_count == 2 && state.core.generation == 1);
    assert(state.core.phase == ASYNC_RUNNING && state.core.result_count == 1);

    start();
    input(work, sizeof(work));
    result(1, true);
    input(ack, sizeof(ack));
    sensor1_value = 0x1951u;
    state.thermal_counter = THERMAL_SAMPLE_INTERVAL - 1u;
    unsigned reads = proof_reads;
    assert(!async_poll_once(&state.core) && gates == 1 && proof_reads == reads);
    assert(state.core.phase == ASYNC_FAULT && run_count == 1);

    puts("PASS continuation, order, proof cap, payload dedup, exact ACK, CMD01 busy, timer and thermal");
    return 0;
}
#endif

#ifdef RV32_QEMU
void _start(void) { qemu_exit((unsigned)main()); }
#endif
