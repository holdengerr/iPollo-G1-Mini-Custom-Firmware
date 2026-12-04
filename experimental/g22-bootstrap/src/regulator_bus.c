#include "firmware.h"

enum { BUS_PORT = 0x4f000004u };
static const uint32_t data_direction = 0x00020000u;
static const uint32_t data_drive = 0x00000200u;
static const uint32_t clock_drive = 0x00040000u;
static const uint32_t data_sample = 2u;
static const uint32_t clock_sample = 4u;
static const uint32_t clear_clock_and_bit10_mask = 0xfffbfbffu;


static void port_set(uint32_t bits)
{
    mcu_write32(BUS_PORT, mcu_read32(BUS_PORT) | bits);
}

static void port_clear(uint32_t bits)
{
    mcu_write32(BUS_PORT, mcu_read32(BUS_PORT) & ~bits);
}

static void port_drop_clock_and_bit10(void)
{
    mcu_write32(BUS_PORT, mcu_read32(BUS_PORT) & clear_clock_and_bit10_mask);
}

/* 0x1f434/470/4ac/4e8/524 perform respectively 40/45/35/35/45
 * increments of a byte on the stack. This carries the original loop counts
 * without claiming a host-compiled cycle-for-cycle delay. */
static void phase_delay(uint8_t iterations)
{
    volatile uint8_t step = 0;
    while (step < iterations) {
        ++step;
    }
}

/* Original byte-counter entries. The two 35-count bodies and the two
 * 45-count bodies are pairwise byte-identical in both verified Mini images. */
void g1_regulator_delay40(void) { phase_delay(40u); }      /* 0x1f434 */
void g1_regulator_delay45(void) { phase_delay(45u); }      /* 0x1f470, 0x1f524 */
void g1_regulator_delay35(void) { phase_delay(35u); }      /* 0x1f4ac, 0x1f4e8 */

/* 0x1db74. Three separate writes establish the initial bus levels. */
static void bus_start(void)
{
    port_clear(data_direction);
    port_set(data_drive);
    port_set(clock_drive);
    g1_regulator_delay40();
    port_clear(data_direction | data_drive);
    g1_regulator_delay40();
    port_drop_clock_and_bit10();
    g1_regulator_delay40();
}

/* 0x1de80. The first two RMWs are distinct in the original. */
static void bus_stop(void)
{
    port_clear(data_direction);
    port_clear(data_direction | data_drive);
    g1_regulator_delay40();
    port_set(clock_drive);
    g1_regulator_delay40();
    port_set(data_drive);
}

static void raise_and_poll_clock(void)
{
    /* Exhausting the 200 probes still falls through to the next phase. */
    for (unsigned attempt = 0; attempt < 200; ++attempt) {
        port_set(clock_drive);
        g1_spin_delay(50u);
        if ((mcu_read32(BUS_PORT) & clock_sample) != 0u) {
            break;
        }
    }
}

/* 0x1dbfc. Last payload byte can bypass a high data sample after the read. */
static uint8_t bus_put_byte(uint8_t byte, bool last_payload)
{
    port_clear(data_direction);
    for (unsigned bit = 0; bit < 8; ++bit) {
        if ((byte & 0x80u) == 0u) {
            port_clear(data_direction | data_drive);
        } else {
            port_set(data_drive);
        }
        g1_regulator_delay45();
        port_set(clock_drive);
        g1_regulator_delay35();
        port_drop_clock_and_bit10();
        byte = (uint8_t)(byte << 1);
    }

    port_set(data_drive);
    port_set(data_direction);
    g1_regulator_delay45();
    raise_and_poll_clock();
    for (unsigned attempt = 0; attempt < 50; ++attempt) {
        g1_regulator_delay40();
        const uint32_t sampled = mcu_read32(BUS_PORT);
        if ((sampled & data_sample) == 0u || last_payload) {
            port_drop_clock_and_bit10();
            port_clear(data_direction | data_drive);
            return 1u;
        }
    }
    port_drop_clock_and_bit10();
    return 0u;
}

/* 0x1def0. Read a byte, MSB first; make final-byte response high. */
static uint8_t bus_get_byte(bool last_payload)
{
    uint8_t byte = 0u;
    port_set(data_direction);
    g1_regulator_delay40();
    raise_and_poll_clock();
    for (unsigned bit = 0; bit < 8; ++bit) {
        port_set(clock_drive);
        g1_regulator_delay35();
        const uint32_t sampled = mcu_read32(BUS_PORT);
        port_drop_clock_and_bit10();
        g1_regulator_delay45();
        byte = (uint8_t)(((unsigned)byte << 1) | ((sampled & data_sample) != 0u));
    }
    port_clear(data_direction);
    if (last_payload) {
        port_set(data_drive);
    } else {
        port_clear(data_direction | data_drive);
    }
    port_set(clock_drive);
    g1_regulator_delay40();
    port_drop_clock_and_bit10();
    return byte;
}

/* 0x1da0c. The selector is sent as one byte; read phase ORs bit 0. */
uint8_t g1_regulator_read(uint8_t address, uint8_t command, uint32_t data, uint8_t count)
{
    bus_start();
    if (bus_put_byte(address, false) != 1u || bus_put_byte(command, false) != 1u) {
        bus_stop();
        return 0u;
    }
    bus_start();
    if (bus_put_byte((uint8_t)(address | 1u), false) != 1u) {
        bus_stop();
        return 0u;
    }
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t byte = bus_get_byte(i + 1u == count);
        mcu_write8(data + i, byte);
    }
    bus_stop();
    return 1u;
}

/* 0x1e104. Prefix and every nonfinal byte must pass the acknowledgment test. */
uint8_t g1_regulator_write(uint8_t address, uint8_t command, uint32_t data, uint8_t count)
{
    bus_start();
    if (bus_put_byte(address, false) != 1u || bus_put_byte(command, false) != 1u) {
        bus_stop();
        return 0u;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (bus_put_byte(mcu_read8(data + i), i + 1u == count) != 1u) {
            bus_stop();
            return 0u;
        }
    }
    bus_stop();
    return 1u;
}

/* 0x1e258 and 0x1e314. Each failed attempt, including the third, waits. */
uint8_t g1_regulator_write_retry(uint8_t address, uint8_t command, uint32_t data, uint8_t count)
{
    for (unsigned attempt = 0; attempt < 3u; ++attempt) {
        if (g1_regulator_write(address, command, data, count) == 1u) {
            return 1u;
        }
        g1_wait_timer0_ticks(2u);
    }
    return 0u;
}

uint8_t g1_regulator_read_retry(uint8_t address, uint8_t command, uint32_t data, uint8_t count)
{
    for (unsigned attempt = 0; attempt < 3u; ++attempt) {
        if (g1_regulator_read(address, command, data, count) == 1u) {
            return 1u;
        }
        g1_wait_timer0_ticks(2u);
    }
    return 0u;
}

static uint32_t read_rail_sample(uint32_t scratch)
{
    const uint32_t high = mcu_read8(scratch + 1u);
    return (high << 8) | mcu_read8(scratch);
}

/* The operations on the pending word, timers and bus are ordered as in 0x1ed88. */
void g1_periodic_regulator_step(bool tuned, uint32_t scratch, uint32_t rail_scratch,
                                uint32_t program_payload, uint32_t program_readback)
{
    if (mcu_read32(0x3df0u) == 1u) {
        mcu_write32(0x3df0u, 0u);
    }
    if (mcu_read32(0x3df4u) == 1u) {
        mcu_write8(rail_scratch, 0u);
        if (g1_regulator_write_retry(0xc0u, 0u, rail_scratch, 1u) == 1u) {
            if (g1_regulator_read(0xc0u, 0x8bu, rail_scratch, 2u) == 0u) {
                g1_debug_text(0x3338u);
            } else {
                g1_debug_u32(0x3348u, read_rail_sample(rail_scratch));
            }
            mcu_write8(rail_scratch, 1u);
            (void)g1_regulator_write_retry(0xc0u, 0u, rail_scratch, 1u);
            if (g1_regulator_read(0xc0u, 0x8bu, rail_scratch, 2u) == 0u) {
                g1_debug_text(0x3338u);
            } else {
                const uint32_t reading = read_rail_sample(rail_scratch);
                g1_debug_u32(0x3362u, reading);
                if (reading + 10u < mcu_read16(0x3dfcu)) {
                    g1_program_regulators(tuned, program_payload, program_readback);
                }
            }
        } else if (g1_regulator_write_retry(0xb4u, 0u, rail_scratch, 1u) == 1u) {
            if (g1_regulator_read(0xb4u, 0x8bu, rail_scratch, 2u) == 0u) {
                g1_debug_text(0x3338u);
            } else {
                const uint32_t reading = read_rail_sample(rail_scratch);
                g1_debug_u32(0x337du, reading);
                if (reading + 10u < mcu_read16(0x3dfau)) {
                    g1_program_regulators(tuned, program_payload, program_readback);
                }
            }
        } else {
            if (g1_regulator_read(0x62u, 0x8bu, rail_scratch, 2u) == 0u) {
                g1_debug_text(0x3398u);
            } else {
                g1_debug_u32(0x33b0u, (read_rail_sample(rail_scratch) * 10u) >> 2);
            }
            if (g1_regulator_read(0x60u, 0x8bu, rail_scratch, 2u) == 0u) {
                g1_debug_text(0x3398u);
            } else {
                const uint32_t reading = (read_rail_sample(rail_scratch) * 15u) >> 3;
                g1_debug_u32(0x33ceu, reading);
                if (reading + 15u < mcu_read16(0x3dfcu)) {
                    g1_program_regulators(tuned, program_payload, program_readback);
                }
            }
        }
        mcu_write32(0x3df4u, 0x1389u);
    }
    g1_regulator_mailbox_step(tuned, scratch);
}
