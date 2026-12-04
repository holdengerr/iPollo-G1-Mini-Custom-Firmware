#include <stdint.h>
#include "direct_regs.h"

void g1_set_clock_control_words(void)
{
    *(volatile uint32_t *)(uintptr_t)G1_REG_ASIC_CLOCK_PRIMARY_GATE = 0x10001u;
    *(volatile uint32_t *)(uintptr_t)G1_REG_ASIC_CLOCK_SECONDARY_GATE = 0x10001u;
}
