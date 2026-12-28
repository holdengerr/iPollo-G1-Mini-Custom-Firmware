#include "bootstrap.h"
#include "rail_probe.h"

struct transaction { uint8_t write, address, command, count; uint16_t value; };
static struct transaction logbuf[64];
static unsigned nlog, bad, scenario;
struct mmio_transaction { uint8_t write; uint32_t address, value; };
static struct mmio_transaction mmio_log[24];
static unsigned nmmio;
static uint32_t scalar[2];
static uint16_t last_limit;

static void note(unsigned write, unsigned addr, unsigned cmd, unsigned count,
                 unsigned value)
{
    if (nlog >= sizeof(logbuf) / sizeof(logbuf[0])) { bad = 1; return; }
    logbuf[nlog++] = (struct transaction){write, addr, cmd, count, value};
}

static void note_mmio(unsigned write, uint32_t address, uint32_t value)
{
    if (nmmio >= sizeof(mmio_log) / sizeof(mmio_log[0])) { bad = 6; return; }
    mmio_log[nmmio++] = (struct mmio_transaction){write, address, value};
}

static uint32_t read32(void *unused, uint32_t address)
{
    (void)unused;
    note_mmio(0, address, 0);
    if (address == 0x40000108u) return scalar[0];
    if (address == 0x40000120u) return scalar[1];
    if (address == 0x41200010u || address == 0x41200030u) return 512u;
    bad = 2;
    return 0;
}

static void write32(void *unused, uint32_t address, uint32_t value)
{
    (void)unused;
    note_mmio(1, address, value);
    if (address == 0x40000108u) scalar[0] = value;
    else if (address == 0x40000120u) scalar[1] = value;
    else if (address != 0x40000100u && address != 0x40000104u &&
             address != 0x40000118u && address != 0x4000011cu &&
             address != 0x41200000u && address != 0x41200020u) bad = 3;
}

static bool reg_read(void *unused, uint8_t address, uint8_t command,
                     uint8_t *bytes, unsigned count)
{
    (void)unused;
    note(0, address, command, count, 0);
    if (address == 0xa0u && command == 4u && count == 1) {
        bytes[0] = scenario == 1 ? 0u : 1u;
        return true;
    }
    if (address == 0xa0u && command == 5u && count == 1) {
        bytes[0] = 1u;
        return true;
    }
    if (address == 0xa0u && command == 0u && count == 4) {
        bytes[0] = bytes[1] = bytes[2] = bytes[3] = 1u;
        return true;
    }
    if (command == 0x40u && count == 2 &&
        ((address == 0xc0u && scenario <= 3) ||
         (address == 0xb4u && scenario == 4))) {
        bytes[0] = (uint8_t)last_limit;
        bytes[1] = (uint8_t)(last_limit >> 8);
        return true;
    }
    if (address == 0xc0u && command == 0x8bu && count == 2 && scenario <= 3) {
        if (scenario == 3) return false;
        uint16_t value = scenario == 0 ? 0x0422u : scenario == 1 ? 0x03d0u : 0u;
        bytes[0] = (uint8_t)value;
        bytes[1] = (uint8_t)(value >> 8);
        return true;
    }
    bad = 4;
    return false;
}

static bool reg_write(void *unused, uint8_t address, uint8_t command,
                      const uint8_t *bytes, unsigned count)
{
    (void)unused;
    uint16_t value = (uint16_t)(bytes[0] | (count == 2 ?
                      ((unsigned)bytes[1] << 8) : 0u));
    note(1, address, command, count, value);
    if ((scenario <= 3 && address != 0xc0u) ||
        (scenario == 4 && address != 0xb4u) ||
        (scenario == 5 && (address == 0xc0u || address == 0xb4u)) ||
        scenario == 6) return false;
    if (command == 0x40u) last_limit = value;
    return true;
}

static void delay(void *unused, unsigned count)
{
    (void)unused;
    if (count != 2 && count != 50 && count != 100) bad = 5;
}

static int check_c0(unsigned expected_target, uint32_t expected_word)
{
    /* At the end of bootstrap, C0 PAGE=1 and its last regulator write is
     * VOUT_COMMAND. Clock/ADC reads do not change the selected regulator page. */
    int last_write = -1, last_page = -1;
    const struct transaction expected[] = {
        {0,0xa0,4,1,0}, {1,0xc0,0,1,0}, {1,0xc0,0x40,2,0x0708},
        {0,0xc0,0x40,2,0}, {1,0xc0,0x24,2,0x05c8},
        {1,0xc0,0x21,2,0x05c8}, {1,0xc0,0,1,1},
        {1,0xc0,0x40,2,0x0578}, {0,0xc0,0x40,2,0},
        {1,0xc0,0x24,2,0x044c}, {1,0xc0,0x21,2,expected_target},
        {0,0xa0,5,1,0}, {0,0xa0,0,4,0},
    };
    if (nlog != sizeof(expected) / sizeof(expected[0])) return 29;
    for (unsigned i = 0; i < nlog; ++i)
        if (logbuf[i].write != expected[i].write ||
            logbuf[i].address != expected[i].address ||
            logbuf[i].command != expected[i].command ||
            logbuf[i].count != expected[i].count ||
            logbuf[i].value != expected[i].value) return 28;
    for (unsigned i = 0; i < nlog; ++i) {
        if (logbuf[i].write && logbuf[i].address == 0xc0u) {
            last_write = (int)i;
            if (logbuf[i].command == 0u) last_page = (int)i;
        }
    }
    if (last_write < 0 || last_page < 0) return 30;
    if (logbuf[last_page].value != 1u ||
        logbuf[last_write].command != 0x21u ||
        logbuf[last_write].value != expected_target) return 31;
    unsigned before = nlog;
    const struct boot_io io = {0, read32, write32, reg_read, reg_write, delay};
    uint32_t word = g1_c0_page1_raw_word(&io);
    if (word != expected_word || nlog != before + 1u) return 32;
    if (logbuf[before].write || logbuf[before].address != 0xc0u ||
        logbuf[before].command != 0x8bu || logbuf[before].count != 2u)
        return 33;
    return 0;
}

static int check_mmio(void)
{
    const struct mmio_transaction expected[] = {
        {1,0x40000100,0x10001}, {1,0x40000104,0x33000000},
        {1,0x40000108,0xaf}, {1,0x40000118,0x10001},
        {1,0x4000011c,0x33000000}, {1,0x40000120,315},
        {0,0x40000108,0}, {0,0x40000120,0},
        {1,0x41200000,2}, {0,0x41200010,0}, {0,0x41200010,0},
        {0,0x41200010,0}, {0,0x41200010,0}, {1,0x41200000,5},
        {1,0x41200020,2}, {0,0x41200030,0}, {0,0x41200030,0},
        {0,0x41200030,0}, {0,0x41200030,0}, {1,0x41200020,5},
    };
    if (nmmio != sizeof(expected) / sizeof(expected[0])) return 50;
    for (unsigned i = 0; i < nmmio; ++i)
        if (mmio_log[i].write != expected[i].write ||
            mmio_log[i].address != expected[i].address ||
            (expected[i].write && mmio_log[i].value != expected[i].value))
            return 51;
    return 0;
}

static int replay(void)
{
    const struct boot_io io = {0, read32, write32, reg_read, reg_write, delay};
    for (scenario = 0; scenario <= 6; ++scenario) {
        nlog = nmmio = bad = last_limit = scalar[0] = scalar[1] = 0;
        struct boot_observation out = {0};
        enum boot_result result = full_bootstrap_rails_clocks_adc(&io, &out);
        if (scenario == 6) {
            if (result != BOOT_REGULATOR_BUS || bad || nmmio != 0) return 60;
            continue;
        }
        if (result != BOOT_OK || bad || out.final_rail_write_readback_qualified)
            return 10 + (int)scenario;
        int mmio = check_mmio();
        if (mmio) return mmio;
        if (scenario <= 3) {
            if (out.regulator_family != 0xc0u) return 20;
            uint32_t expected = scenario == 0 ? 0x6ac00422u :
                                scenario == 1 ? 0x6ac003d0u :
                                scenario == 2 ? 0x6ac00000u : 0x6aff0002u;
            int check = check_c0(scenario == 1 ? 0x03d4u : 0x0424u, expected);
            if (check || bad) return check ? check : 34;
        } else {
            if (out.regulator_family != (scenario == 4 ? 0xb4u : 0x60u)) return 40;
            for (unsigned i = 0; i < nlog; ++i)
                if (logbuf[i].command == 0x8bu) return 41;
            /* The application checks family and reports unsupported without
             * calling g1_c0_page1_raw_word; no probe is appropriate here. */
        }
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
