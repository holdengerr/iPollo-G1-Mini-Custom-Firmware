#include "firmware.h"
void source_service_core_mailbox(void);

/* Stock RV32 reconstruction. Function offsets in comments use saved Ghidra labels. */
enum {
    RAM_TIMER0_TICK = 0x3de4,
    RAM_TIMER3_NOTICE = 0x3de8,
    RAM_LOCAL_CHIP = 0x3e00,
    RAM_RELAY_SEND_DELAY = 0x6dd0,
    RAM_STATUS_DELAY = 0x6dd4,
    RAM_WATCHDOG_DELAY = 0x6dd8,
    RAM_REBUILD_REQUEST = 0x6ddd,
    RAM_WATCHDOG_TOTAL = 0x6de0,
    RAM_PROTECT_ACTIVE = 0x6de4,
    RAM_RELAY_MODE_DELAY = 0x6de8,
    RAM_GOVERNOR_DELAY = 0x6dec,
    RAM_RECENT_WATCHDOG_COUNT = 0x6df0,
    RAM_STATUS_WORD = 0x6fd0,
    RAM_PROGRESS_PREVIOUS = 0x6fd4,
    RAM_UNCHANGED_SAMPLES = 0x6fd8,
    RAM_CLOCK_SCALAR = 0x6fdc,
    RAM_SAMPLE_BASELINE = 0x6fe0,
    TIMER_SERVICE_MASK = 0x4f00002c,
    TIMER_PENDING = 0x4f000054,
    TIMER_ACK = 0x4f000060,
};


/* Other reconstructed portions of 0x2062c, in their original call order. */

/* 0x1d774. The original performs a volatile stack-counter decrement and a NOP
 * on the taken path. This spelling preserves the count, including the final
 * decrement from zero. It gives no instruction-cycle contract for a C build. */
void g1_spin_delay(uint32_t count)
{
    volatile uint32_t remaining = count;
    uint32_t prior;
    do {
        prior = remaining;
        remaining = prior - 1u;
    } while (prior != 0);
}

uint32_t g1_timer0_ticks(void)                                        /* 0x1d810 */
{
    return mcu_read32(RAM_TIMER0_TICK);
}

void g1_wait_timer0_ticks(uint16_t ticks)                             /* 0x1d7b4 */
{
    /* 0x1d7d0 latches the target once. The misleading decompiler expression
     * compares two reads of the same global. 0x1d7f0 is unsigned SLTU. */
    const uint32_t target = mcu_read32(RAM_TIMER0_TICK) + ticks;
    uint32_t remaining = 0x4000000u;
    while (mcu_read32(RAM_TIMER0_TICK) < target) {
        /* This source-only replacement parks on a missing Timer0 tick rather
         * than issuing later rail/ASIC operations after an unbounded wait. */
        if (--remaining == 0) {
            mcu_write32(0x4f000208u, 0x4643ff02u);
            for (;;) {}
        }
    }
}

void g1_reset_asic_gates(void)                                       /* 0x228b8 */
{
    mcu_write32(G1_REG_ASIC_CLOCK_PRIMARY_GATE, 0x10000);
    mcu_write32(G1_REG_ASIC_CLOCK_SECONDARY_GATE, 0x10000);
    g1_spin_delay(10000);
    source_service_core_mailbox();
    mcu_write32(G1_REG_ASIC_RESET_RMW, mcu_read32(G1_REG_ASIC_RESET_RMW) & ~UINT32_C(0x40));
    mcu_write32(G1_REG_ASIC_RESET_SEQUENCE, 0);
    g1_spin_delay(100);
    source_service_core_mailbox();
    mcu_write32(G1_REG_ASIC_RESET_RMW, mcu_read32(G1_REG_ASIC_RESET_RMW) | UINT32_C(0x40));
    mcu_write32(G1_REG_ASIC_RESET_SEQUENCE, 0x0000ffff);                         /* 0x2293c, omitted from C view */
    mcu_write32(G1_REG_ASIC_RESET_SEQUENCE, UINT32_MAX);
    g1_spin_delay(10000);
    source_service_core_mailbox();
}

void g1_set_clock_control_words(void)                                /* 0x23070 */
{
    mcu_write32(G1_REG_ASIC_CLOCK_PRIMARY_GATE, 0x10001);
    mcu_write32(G1_REG_ASIC_CLOCK_SECONDARY_GATE, 0x10001);
}

void g1_program_clock_scalars(void)                                  /* 0x23370 */
{
    mcu_write32(G1_REG_ASIC_CLOCK_PRIMARY_GATE, 0x10001);
    mcu_write32(G1_REG_ASIC_CLOCK_PRIMARY_CTRL, 0x33000000);
    mcu_write32(G1_REG_ASIC_CLOCK_PRIMARY_SCALAR, mcu_read32(RAM_CLOCK_SCALAR));
    mcu_write32(G1_REG_ASIC_CLOCK_SECONDARY_GATE, 0x10001);
    mcu_write32(G1_REG_ASIC_CLOCK_SECONDARY_CTRL, 0x33000000);
    mcu_write32(G1_REG_ASIC_CLOCK_SECONDARY_SCALAR, (mcu_read32(RAM_CLOCK_SCALAR) * 18u) / 10u);
    /* The log uses an explicit MMIO readback at 0x233f4. */
    g1_debug_u32(0x369a, mcu_read32(G1_REG_ASIC_CLOCK_PRIMARY_SCALAR) * 12u);
}

const struct g1_clock_guards g1_stock_guards = {0x9f, 0x79};
const struct g1_clock_guards g1_2100_guards = {0xae, 0xb0};

/* 0x23418. Guards represent alternative file bytes, not a runtime selector
 * in the shipped firmware. Both images reprogram the clocks after this branch. */
static void adjust_clock_and_program(uint8_t up, const struct g1_clock_guards *guards)
{
    if (up != 0) {
        if (mcu_read32(RAM_CLOCK_SCALAR) <= guards->up_inclusive) {
            mcu_write32(RAM_CLOCK_SCALAR, mcu_read32(RAM_CLOCK_SCALAR) + 1u);
        }
    } else if (mcu_read32(RAM_CLOCK_SCALAR) >= guards->down_inclusive) {
        mcu_write32(RAM_CLOCK_SCALAR, mcu_read32(RAM_CLOCK_SCALAR) - 1u);
    }
    g1_program_clock_scalars();
}

/* 0x2062c watchdog slice, between proof enqueue and result transmission. */
void g1_progress_watchdog_step(void)
{
    uint32_t previous;
    if (mcu_read32(RAM_WATCHDOG_DELAY) != 1u) return;
    mcu_write32(RAM_WATCHDOG_DELAY, 101);
    g1_debug_u32(0x35f0, mcu_read32(G1_REG_CORE_PROGRESS));
    previous = mcu_read32(RAM_PROGRESS_PREVIOUS);
    if (previous == mcu_read32(G1_REG_CORE_PROGRESS)) {
        mcu_write32(RAM_UNCHANGED_SAMPLES, mcu_read32(RAM_UNCHANGED_SAMPLES) + 1u);
    } else {
        mcu_write32(RAM_PROGRESS_PREVIOUS, mcu_read32(G1_REG_CORE_PROGRESS));
        mcu_write32(RAM_UNCHANGED_SAMPLES, 0);
    }
    if (mcu_read32(RAM_UNCHANGED_SAMPLES) <= 5u) return;
    if (mcu_read8(RAM_PROTECT_ACTIVE) == 0) {
        g1_reset_asic_gates();
        for (uint8_t i = 0; i < 20; ++i) mcu_write32(G1_REG_CORE_READY, 0);
        mcu_write32(G1_REG_CORE_JOB_META_2C, mcu_read32(G1_REG_CORE_JOB_META_2C) + 0x10000u);
        mcu_write32(G1_REG_CORE_START, 1);
        mcu_write32(RAM_WATCHDOG_TOTAL, mcu_read32(RAM_WATCHDOG_TOTAL) + 1u);
        mcu_write8(RAM_RECENT_WATCHDOG_COUNT, (uint8_t)(mcu_read8(RAM_RECENT_WATCHDOG_COUNT) + 1u));
        if (mcu_read8(RAM_RECENT_WATCHDOG_COUNT) > 3u) mcu_write32(RAM_GOVERNOR_DELAY, 1);
        g1_debug_u32(0x35f4, mcu_read32(RAM_WATCHDOG_TOTAL));
    } else {
        g1_debug_text(0x3617);
    }
    mcu_write32(RAM_UNCHANGED_SAMPLES, 0);
}

/* 0x2062c governor tail. A down decision can be forced by the fourth watchdog
 * recovery. A clean window requests an upstep even at the upper guard. */
void g1_governor_step(const struct g1_clock_guards *guards)
{
    if (mcu_read32(RAM_GOVERNOR_DELAY) != 1u) return;
    mcu_write32(RAM_GOVERNOR_DELAY, 0x3a99);
    if (mcu_read8(RAM_RECENT_WATCHDOG_COUNT) < 4u) {
        if (mcu_read8(RAM_RECENT_WATCHDOG_COUNT) < 2u) {
            mcu_write8(RAM_REBUILD_REQUEST, 1);
            adjust_clock_and_program(1, guards);
            g1_job_load_current();
            mcu_write32(G1_REG_CORE_JOB_META_2C, mcu_read32(G1_REG_CORE_JOB_META_2C) + 0x1000000u);
            mcu_write32(G1_REG_CORE_START, 1);
        }
    } else {
        mcu_write8(RAM_REBUILD_REQUEST, 1);
        adjust_clock_and_program(0, guards);
        g1_job_load_current();
        mcu_write32(G1_REG_CORE_JOB_META_28, mcu_read32(G1_REG_CORE_JOB_META_28) + 0x2000u);
        mcu_write32(G1_REG_CORE_START, 1);
    }
    mcu_write8(RAM_RECENT_WATCHDOG_COUNT, 0);
}

static void fill_short_frame_crc(uint8_t frame[8])
{
    const uint16_t crc = g1_crc16_bytes(frame + 2, 4);
    frame[6] = (uint8_t)(crc >> 8);
    frame[7] = (uint8_t)crc;
}

static void status_and_guard_step(void)                             /* 0x212ac..0x21414 slice */
{
    if (mcu_read32(RAM_STATUS_DELAY) != 1u) return;
    uint8_t frame[8] = {0xff, 0x55, 3};
    mcu_write32(RAM_STATUS_DELAY, 0x1389);
    frame[3] = mcu_read8(RAM_LOCAL_CHIP);
    mcu_write16(RAM_STATUS_WORD, g1_sample_sensor0_bcd());             /* 0x21322 */
    frame[4] = mcu_read8(RAM_STATUS_WORD + 1u);                       /* 0x21326 */
    frame[5] = (uint8_t)mcu_read16(RAM_STATUS_WORD);                   /* 0x21332 */
    fill_short_frame_crc(frame);
    g1_uart_tx_bytes(G1_UART_HOST, frame, sizeof frame);

    mcu_write16(RAM_STATUS_WORD, g1_sample_sensor1_bcd());
    /* Packed display-value comparisons. The conversion is not yet assigned
     * a temperature transfer function or treated as a binary centidegree. */
    if (mcu_read16(RAM_STATUS_WORD) < 0x1951u) {
        if (mcu_read16(RAM_STATUS_WORD) < 0x1650u) mcu_write8(RAM_PROTECT_ACTIVE, 0);
    } else {
        g1_set_clock_control_words();
        mcu_write8(RAM_PROTECT_ACTIVE, 1);
        mcu_write8(RAM_REBUILD_REQUEST, 1);
    }
    mcu_write8(RAM_LOCAL_CHIP, (uint8_t)(mcu_read32(G1_REG_CONTROLLER_TAG) & 0xfu));
}

static void relay_mode_step(void)                                   /* 0x2062c, before governor */
{
    if (mcu_read32(RAM_RELAY_MODE_DELAY) != 1u) return;
    uint8_t frame[8] = {0xff, 0x55, 2, 0, 0xa3, 0xa3};
    mcu_write32(RAM_RELAY_MODE_DELAY, 0);
    frame[3] = mcu_read8(RAM_LOCAL_CHIP);
    fill_short_frame_crc(frame);
    g1_uart_tx_bytes(G1_UART_RELAY, frame, sizeof frame);
}

static void clear_expired_rx(uint32_t countdown, uint32_t count, uint32_t control)
{
    if (mcu_read32(countdown) != 1u) return;
    mcu_write16(count, 0);
    mcu_write32(control, 2);
    mcu_write32(countdown, 0);
}

/* 0x2062c. No concurrency lock is added around the original foreground RAM
 * and IRQ-shared state. This is a reconstruction, not a safer rewrite. */
void g1_foreground_job_step(const struct g1_clock_guards *guards, uint32_t diagnostic_reply)
{
    clear_expired_rx(0x3e10, 0x3e0c, 0x4f000188);
    g1_primary_uart_timeout_step();
    clear_expired_rx(0x3e28, 0x3e20, 0x4f000588);
    g1_diagnostic_request_step(diagnostic_reply);
    g1_uart_receive_step();
    g1_uart_relay_receive_step();
    g1_send_pending_work_relay();
    g1_queue_asic_completion();
    g1_progress_watchdog_step();
    g1_service_result_tx();
    status_and_guard_step();
    relay_mode_step();
    g1_governor_step(guards);
}
