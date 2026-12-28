#include "mcu_io.h"

uint8_t mcu_read8(uint32_t address)
{
    return *(volatile const uint8_t *)(uintptr_t)address;
}

uint32_t mcu_read32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

void mcu_write32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}
