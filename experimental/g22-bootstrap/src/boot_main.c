#include "bootstrap.h"
#include "firmware.h"
#include "continuous_runtime.h"

void full_target_boot_io(struct boot_io *);

#ifndef BOOT_ALLOW_UNQUALIFIED_RAILS
#define BOOT_ALLOW_UNQUALIFIED_RAILS 0
#endif

static void witness(uint32_t word) { mcu_write32(0x4f000208u, word); }

static void init_primary_uart(void)
{
    const uint32_t port = G1_UART_HOST;
    mcu_write32(port + 0x40u, 0u);
    mcu_write32(port + 0x20u, 3u);
    mcu_write32(port + 0x2cu, 0u);
    mcu_write32(port + 4u, 5u);
    mcu_write32(port + 8u, 6u);
    mcu_write32(port + 0xcu, 3u);
}

static void init_timer0(void)
{
    mcu_write32(0x4f000064u, 0u);
    mcu_write32(0x4f000068u, 0xfu);
    mcu_write32(0x4f000030u, 200000u);
    mcu_write32(0x4f000038u, 20000u);
    mcu_write32(0x4f000040u, 4000000u);
    mcu_write32(0x4f000048u, 100000000u);
    mcu_write32(0x4f000060u, 0xfu);
    mcu_write32(0x4f00002cu, 1u);
    mcu_write32(0x4f000058u, 0u);
    mcu_write32(0x3de4u, 0u);
    mcu_write32(0x4f000024u, 0x88ca6bffu);
    mcu_write32(0x4f000020u, 3u);
    uint32_t mie_timer = 0x80u;
    __asm__ volatile("csrs mie, %0\n csrsi mstatus, 8" : : "r"(mie_timer) : "memory");
}

__attribute__((noipa))
void full_boot_main(void)
{
    witness(0x46430001u);
    init_primary_uart();
    init_timer0();
    struct boot_observation state = {0};
    struct boot_io io;
    full_target_boot_io(&io);
    enum boot_result result = full_bootstrap_rails_clocks_adc(&io, &state);
    if (result != BOOT_OK) {
        witness(0x4643f000u | (uint32_t)result);
        __asm__ volatile("csrci mstatus, 8" ::: "memory");
        return;
    }
    mcu_write32(0x6fe0u, state.adc_baseline);
    mcu_write32(0x6fe4u, 0u);
    mcu_write8(0x6de4u, 0u);
    for (unsigned i = 0; i < 4; ++i) mcu_write8(0x6fe8u + i, state.trims[i]);
    witness(0x46430002u);
#if !BOOT_ALLOW_UNQUALIFIED_RAILS
    witness(0x4643ee01u);
    __asm__ volatile("csrci mstatus, 8" ::: "memory");
    return;
#else
    /* This source profile remains gated until rail targets and boot selection
     * have an independent physical qualification. */
    g1_reset_asic_gates();
    g1_init_asic_banks();
    g1_configure_asic_mode(1u);
    witness(0x46430003u);
    __asm__ volatile("csrci mstatus, 8" ::: "memory");
    seam_layout_entry_c();
#endif
}
