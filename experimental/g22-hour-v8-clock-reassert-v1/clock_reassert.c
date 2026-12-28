/* One-variable offline variant of the frozen hour-v8 A4 support source.
 * Source base SHA-256: 8132c35800caef5f726de371627d9654522cfde693456629f4723f1ad17a7a14.
 * This file is not linked into any deployment image. */
#include "firmware.h"

#ifndef E_INIT_HOSTED
__attribute__((noipa))
uint32_t mcu_read32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

__attribute__((noipa))
void mcu_write32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}
#endif

/* Stock g1_program_clock_scalars() six-store sequence, without its debug
 * readback/log. Reuses the scalar left in RAM by the retained tuned startup. */
__attribute__((noipa))
static uint32_t divide10_rv32i(uint32_t number)
{
    uint32_t quotient = 0, remainder = 0;
    for (int bit = 31; bit >= 0; --bit) {
        remainder = (remainder << 1) | ((number >> bit) & 1u);
        if (remainder >= 10u) {
            remainder -= 10u;
            quotient |= 1u << bit;
        }
    }
    return quotient;
}

__attribute__((noipa))
static void reassert_stock_clock_triplets_once(void)
{
    const uint32_t scalar = mcu_read32(0x6fdcu);
    if (scalar != 175u) {
        mcu_write32(0x4f000208u, 0x4dc5ff01u);
        for (;;) { }
    }
    if ((mcu_read32(0x6de4u) & 0xffu) != 0u) {
        mcu_write32(0x4f000208u, 0x4dc5ff02u);
        for (;;) { }
    }
    mcu_write32(0x40000100u, 0x10001u);
    mcu_write32(0x40000104u, 0x33000000u);
    mcu_write32(0x40000108u, scalar);
    mcu_write32(0x40000118u, 0x10001u);
    mcu_write32(0x4000011cu, 0x33000000u);
    mcu_write32(0x40000120u, divide10_rv32i(scalar * 18u));
}

__attribute__((noipa))
void e_init_bringup(void)
{
    g1_reset_asic_gates();
    g1_init_asic_banks();
    g1_configure_asic_mode(1);
    reassert_stock_clock_triplets_once();
}
