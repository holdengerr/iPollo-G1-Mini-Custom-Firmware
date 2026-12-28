#include "bootstrap.h"

static unsigned scenario, writes, reads, delays, bad;
static uint16_t last_limit, final_voltage;
static uint32_t clock_values[2], adc_count[2];

static uint32_t read32(void *context, uint32_t address)
{
    (void)context;
    if (address == 0x40000108u) return scenario == 4 ? 0 : clock_values[0];
    if (address == 0x40000120u) return clock_values[1];
    if (address == 0x41200010u) { ++adc_count[0]; return 512u; }
    if (address == 0x41200030u) { ++adc_count[1]; return 512u; }
    bad = 1;
    return 0;
}

static void write32(void *context, uint32_t address, uint32_t value)
{
    (void)context;
    ++writes;
    if (address == 0x40000108u) clock_values[0] = value;
    if (address == 0x40000120u) clock_values[1] = value;
    if (address != 0x40000100u && address != 0x40000104u &&
        address != 0x40000108u && address != 0x40000118u &&
        address != 0x4000011cu && address != 0x40000120u &&
        address != 0x41200000u && address != 0x41200020u) bad = 2;
}

static bool reg_read(void *context, uint8_t addr, uint8_t cmd, uint8_t *bytes, unsigned size)
{
    (void)context;
    ++reads;
    if (addr == 0xa0u && cmd == 4u && size == 1) {
        bytes[0] = scenario == 7 ? 0 : 1;
        return true;
    }
    if (addr == 0xa0u && cmd == 5u && size == 1) {
        bytes[0] = scenario == 3 ? 0 : 1;
        return true;
    }
    if (addr == 0xa0u && cmd == 0u && size == 4) {
        if (scenario == 8) return false;
        bytes[0] = scenario == 5 ? 0x51u : 1u;
        bytes[1] = bytes[2] = bytes[3] = 2u;
        return true;
    }
    if (cmd == 0x40u && size == 2) {
        bytes[0] = (uint8_t)last_limit;
        bytes[1] = (uint8_t)(last_limit >> 8);
        return true;
    }
    bad = 3;
    return false;
}

static bool reg_write(void *context, uint8_t addr, uint8_t cmd,
                      const uint8_t *bytes, unsigned size)
{
    (void)context;
    if (scenario == 0 || scenario == 3 || scenario == 4 || scenario == 5 ||
        scenario == 7 || scenario == 8) {
        if (addr != 0xc0u) return false;
    } else if (scenario == 1) {
        if (addr != 0xb4u) return false;
    } else if (scenario == 2) {
        if (addr == 0xc0u || addr == 0xb4u) return false;
    } else if (scenario == 6) return false;
    if (size == 0 || size > 2) { bad = 4; return false; }
    if (cmd == 0x40u) last_limit = (uint16_t)bytes[0] | (uint16_t)bytes[1] << 8;
    if (cmd == 0x21u && size == 2)
        final_voltage = (uint16_t)bytes[0] | (uint16_t)bytes[1] << 8;
    ++writes;
    return true;
}

static void delay(void *context, unsigned count)
{
    (void)context;
    if (count != 2 && count != 50 && count != 100) bad = 5;
    ++delays;
}

static int replay(void)
{
    const struct boot_io io = {0, read32, write32, reg_read, reg_write, delay};
    for (scenario = 0; scenario < 9; ++scenario) {
        writes = reads = delays = bad = last_limit = final_voltage = 0;
        clock_values[0] = clock_values[1] = adc_count[0] = adc_count[1] = 0;
        struct boot_observation out = {0};
        enum boot_result result = full_bootstrap_rails_clocks_adc(&io, &out);
        if (scenario == 6) {
            if (result != BOOT_REGULATOR_BUS || adc_count[0] != 0) return 20;
            continue;
        }
        if (scenario == 4) {
            if (result != BOOT_CLOCK_READBACK || adc_count[0] != 0) return 21;
            continue;
        }
        if (bad || result != BOOT_OK || adc_count[0] != 4 || adc_count[1] != 4 ||
            out.adc_baseline != 0 ||
            out.rail_setpoint_a != (scenario == 7 ? 0x03ebu : 0x043du) ||
            out.rail_setpoint_b != (scenario == 7 ? 0x03d4u : 0x0424u) ||
            out.final_rail_write_readback_qualified ||
            out.primary_scalar != (scenario == 3 ? 0x87u : 0xafu) ||
            out.secondary_scalar != out.primary_scalar * 18u / 10u ||
            out.regulator_family != (scenario == 1 ? 0xb4u : scenario == 2 ? 0x60u : 0xc0u) ||
            final_voltage != (scenario == 1 ? 0x043du : scenario == 2 ? 0x0212u :
                              scenario == 7 ? 0x03d4u : 0x0424u) ||
            out.trims[0] != ((scenario == 5 || scenario == 8) ? 0u : 1u))
            return 10 + scenario;
    }
    return 0;
}

void _start(void)
{
    register int result __asm__("a0") = replay();
    register int syscall __asm__("a7") = 93;
    __asm__ volatile("ecall" : : "r"(result), "r"(syscall) : "memory");
    for (;;) {}
}
