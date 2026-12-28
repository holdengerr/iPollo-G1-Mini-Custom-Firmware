/* Linux QEMU RV32I probe of the actual async/timer source with mock MMIO. */
#include <stdbool.h>
#include <stdint.h>

#define ASYNC_HOSTED 1
#define TIMER3_MIN_EVENT_GAP 4096u
#define PROGRESS_SAMPLE_INTERVAL 16u
#include "async_runtime.c"

static uint32_t pending, mask = 15u, gpio = 0x10e00u, ready_value;
static uint32_t progress_value = 0x12345678u, last_witness, meta2c_value;
static unsigned resets, ready_clears;
static uint8_t notice;
static uint32_t mmio_order[16];
static unsigned mmio_count, runs, result_reads;

uint32_t d_runtime_endpoint(void) { return 0x5b95fcd3u; }
void g1_reset_asic_gates(void) { ++resets; }
uint16_t async_host_sensor0(void) { return 0x1561u; }
uint16_t async_host_sensor1(void) { return 0x1566u; }
void async_host_gate_clocks(void) { }
uint32_t async_host_read32(uint32_t address)
{
    if (address == TIMER_PENDING) return pending;
    if (address == TIMER_SERVICE_MASK) return mask;
    if (address == GPIO_CONTROL) return gpio;
    if (address == UART_STATUS) return TX_READY;
    if (address == READY) return ready_value;
    if (address == PROGRESS) return progress_value;
    if (address == META_2C) return meta2c_value;
    if (address == NONCE_HI || address == NONCE_LO ||
        (address >= PROOF && address <= PROOF+4u*41u)) {
        ++result_reads; return address;
    }
    return 0;
}
void async_host_write32(uint32_t address, uint32_t value)
{
    if (address == TIMER_SERVICE_MASK) mask = value;
    if (address == GPIO_CONTROL) gpio = value;
    if (address == RUN) ++runs;
    if (address == META_2C) meta2c_value = value;
    if (address == READY && value == 0u) ++ready_clears;
    if (address == RESULT_SLOT) last_witness = value;
    if ((address == TIMER_SERVICE_MASK || address == TIMER_ACK ||
         address == TIMER_CONTROL || address == GPIO_CONTROL) && mmio_count < 16u)
        mmio_order[mmio_count++] = address;
    (void)value;
}
uint8_t async_host_read8(uint32_t address)
{
    return address == TIMER3_NOTICE ? notice : 0;
}
void async_host_write8(uint32_t address, uint8_t value)
{
    if (address == TIMER3_NOTICE) {
        notice = value;
        if (mmio_count < 16u) mmio_order[mmio_count++] = address;
    }
}

static int probe(void)
{
    state.timer3_saw_low_after_ack = true;
    pending = TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 1u ||
        state.timer3_gap_remaining != TIMER3_MIN_EVENT_GAP ||
        (gpio & GPIO_SELECTOR3_BIT) != 0) return 1;
    const uint32_t sequence[8] = {TIMER_SERVICE_MASK, TIMER_ACK, TIMER3_NOTICE,
        TIMER_SERVICE_MASK, TIMER3_NOTICE, TIMER_CONTROL, TIMER_CONTROL, GPIO_CONTROL};
    if (mmio_count != 8u) return 2;
    for (unsigned i = 0; i < 8; ++i) if (mmio_order[i] != sequence[i]) return 3;
    for (unsigned i = 0; i < 3; ++i) if (!timer3_step(&state)) return 4;
    if (timer3_step(&state) || state.timer3_events != 1u) return 5;
    state.timer3_events = 0; state.timer3_gap_remaining = 0;
    state.timer3_saw_low_after_ack = true; gpio = 0x10e00u;
    if (!timer3_step(&state)) return 6;
    pending = 0;
    if (!timer3_step(&state)) return 7;
    pending = TIMER3_BIT;
    if (!timer3_step(&state) || !timer3_step(&state) || !timer3_step(&state) ||
        state.timer3_events != 2u) return 8;

    struct async_ops ops;
    ops.context=&state; ops.stage_run=stage_run; ops.work_accept_reply=accept_reply;
    ops.ready=ready_once; ops.collect=collect; ops.send=send_result;
    ops.thermal_ok=thermal_ok; ops.event=event;
    async_init(&state.core, &ops);
    uint8_t work[ASYNC_WORK_BYTES];
    for (unsigned i = 0; i < ASYNC_WORK_BYTES; ++i) work[i]=(uint8_t)i;
    work[0]=0xff; work[1]=0x55; work[2]=work[3]=0;
    uint16_t crc=crc16(work+2, ASYNC_WORK_BYTES-4);
    work[258]=(uint8_t)(crc>>8); work[259]=(uint8_t)crc;
    ready_value=0;
    for (unsigned i=0;i<ASYNC_WORK_BYTES;++i) consume_byte(&state, work[i]);
    if (state.core.phase != ASYNC_RUNNING || state.core.generation != 1 || runs != 1) return 9;
    work[10]^=0x5a;
    crc=crc16(work+2, ASYNC_WORK_BYTES-4);
    work[258]=(uint8_t)(crc>>8); work[259]=(uint8_t)crc;
    for (unsigned i=0;i<ASYNC_WORK_BYTES;++i) consume_byte(&state, work[i]);
    if (state.core.phase != ASYNC_RUNNING || state.core.generation != 2 || runs != 2) return 10;
    for (unsigned generation=3;generation<=240;++generation) {
        work[10]^=(uint8_t)generation;
        crc=crc16(work+2, ASYNC_WORK_BYTES-4);
        work[258]=(uint8_t)(crc>>8); work[259]=(uint8_t)crc;
        for (unsigned i=0;i<ASYNC_WORK_BYTES;++i) consume_byte(&state, work[i]);
        if (state.core.phase != ASYNC_RUNNING || state.core.generation != generation || runs != generation)
            return 13;
    }
    state.ready_low_turns=PROGRESS_SAMPLE_INTERVAL-1u;
    if (!async_poll_once(&state.core) || state.progress_samples != 1 || state.progress_changed)
        return 14;
    progress_value++;
    state.ready_low_turns=PROGRESS_SAMPLE_INTERVAL-1u;
    if (!async_poll_once(&state.core) || state.progress_samples != 2 || !state.progress_changed)
        return 15;
    state.timer3_events=255; state.timer3_gap_remaining=0;
    state.timer3_saw_low_after_ack=true; pending=TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 256 ||
        (last_witness & 0xff000000u) != 0x50000000u ||
        ((last_witness>>12)&0xffu) != 240u ||
        (last_witness&0xfffu) != 256u)
        return 16;
    state.timer3_events=1023; state.timer3_gap_remaining=0;
    state.timer3_saw_low_after_ack=true; pending=TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 1024 ||
        (last_witness & 0xff000000u) != 0x50000000u ||
        ((last_witness >> 12) & 0xffu) != 240u ||
        (last_witness & 0xfffu) != 1024u) return 17;
    state.timer3_events=2048; state.timer3_gap_remaining=0;
    state.timer3_saw_low_after_ack=true; pending=TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 2049 ||
        (last_witness >> 24) != 0x50u || ((last_witness >> 12) & 0xffu) != 240u ||
        (last_witness & 0xfffu) != 2049u) return 20;
    state.timer3_events=4095; state.timer3_gap_remaining=0;
    state.timer3_saw_low_after_ack=true; pending=TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 4096 ||
        (last_witness >> 24) != 0x51u || (last_witness & 0xfffu) != 0u) return 21;
    state.timer3_events=8191; state.timer3_gap_remaining=0;
    state.timer3_saw_low_after_ack=true; pending=TIMER3_BIT;
    if (!timer3_step(&state) || state.timer3_events != 8192 ||
        (last_witness >> 24) != 0x52u || (last_witness & 0xfffu) != 0u) return 22;
    ready_value=1;
    if (!async_poll_once(&state.core) || state.core.phase != ASYNC_ACK_PENDING ||
        result_reads != 44) return 11;
    const uint8_t ack[8]={0xff,0x55,5,0,0xa5,0xa5,0xbb,0x81};
    if (!async_accept_ack(&state.core,ack) || state.core.phase != ASYNC_IDLE ||
        last_witness != 0x4dc400f0u) return 12;
    /* Separate work generation: prove six flat samples reach stock-order
     * rescue and the hour witness is unambiguous at generation 240. */
    state.core.phase=ASYNC_RUNNING;
    state.progress_last=progress_value;
    state.watchdog_rescues=0;
    state.watchdog_equal_samples=0;
    meta2c_value=0x12340000u;
    ready_value=0;
    for (unsigned i=0;i<6;++i) {
        state.ready_low_turns=PROGRESS_SAMPLE_INTERVAL-1u;
        if (!async_poll_once(&state.core)) return 18;
    }
    if (resets != 1u || ready_clears != 21u ||
        meta2c_value != 0x12350000u ||
        last_witness != (0x50000000u | 3u<<22 | 3u<<20 | 240u<<12 | 1u)) return 19;
    return 0;
}

__attribute__((noreturn)) void _start(void)
{
    register long a0 __asm__("a0") = probe();
    register long a7 __asm__("a7") = 93; /* Linux exit, QEMU user mode. */
    __asm__ volatile("ecall" : : "r"(a0), "r"(a7) : "memory");
    for (;;) { }
}
