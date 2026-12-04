/* Capture every mock read/write for exact initializer comparison and A4 validation. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "firmware.h"

static uint32_t reset_word, ticks;
static unsigned input_at, input_count, reply_count, entered;
static uint32_t report;
static uint8_t input[9], reply[8];
static bool tx_ready, print_init, saw_init;

uint32_t mcu_read32(uint32_t address)
{
    uint32_t value = 0;
    if (address == 0x3de4u) value = ticks++;
    else if (address == G1_REG_ASIC_RESET_RMW) value = reset_word;
    else if (address == G1_UART_HOST + 0x14u) value = (input_at < input_count ? 1 : 0) | (tx_ready ? 0x40 : 0);
    else if (address == G1_UART_HOST) { assert(input_at < input_count); value = input[input_at++]; }
    if (print_init) printf("r %08x %08x\n", address, value);
    return value;
}

void mcu_write32(uint32_t address, uint32_t value)
{
    if (print_init) printf("w %08x %08x\n", address, value);
    if (address == G1_REG_ASIC_RESET_RMW) reset_word = value;
    if (address == G1_UART_HOST) { assert(reply_count < sizeof(reply)); reply[reply_count++] = (uint8_t)value; }
    if (address == 0x41000080u) saw_init = true;
    if (address == 0x4f000208u) report = value;
}

void source_async_enter(void) { ++entered; }
void source_async_handoff(void);

static void commands(void)
{
    static const uint8_t command[] = {0xff, 0x55, 2, 0, 0xa4, 0xa4, 0xc9, 0xbc};
    static const uint8_t expected[] = {0xff, 0x55, 3, 0, 0xa4, 0xa4, 0xbf, 0x08};
    for (unsigned scenario = 0; scenario < 5; ++scenario) {
        memcpy(input, command, sizeof(command));
        input_at = reply_count = entered = report = ticks = 0;
        saw_init = false;
        tx_ready = scenario != 4;
        input_count = scenario == 2 ? 7 : scenario == 3 ? 9 : 8;
        if (scenario == 1) input[6] ^= 1;
        source_async_handoff();
        if (scenario == 0) {
            assert(entered == 1 && saw_init && report == 0x4db5e102u);
            assert(reply_count == sizeof(expected) && memcmp(reply, expected, sizeof(expected)) == 0);
        } else {
            assert(entered == 0 && !saw_init && report == 0x674c1202u && reply_count == 0);
        }
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "a4") == 0) {
        commands();
        return 0;
    }
    reset_word = 0x40;
    print_init = true;
    g1_reset_asic_gates();
    g1_init_asic_banks();
    g1_configure_asic_mode(1);
    return 0;
}
