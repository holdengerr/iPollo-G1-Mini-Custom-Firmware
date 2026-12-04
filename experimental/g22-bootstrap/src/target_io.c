#include "firmware.h"
#include "bootstrap.h"

uint8_t mcu_read8(uint32_t address) { return *(volatile const uint8_t *)(uintptr_t)address; }
uint16_t mcu_read16(uint32_t address) { return *(volatile const uint16_t *)(uintptr_t)address; }
uint32_t mcu_read32(uint32_t address) { return *(volatile const uint32_t *)(uintptr_t)address; }
void mcu_write8(uint32_t address, uint8_t value) { *(volatile uint8_t *)(uintptr_t)address = value; }
void mcu_write16(uint32_t address, uint16_t value) { *(volatile uint16_t *)(uintptr_t)address = value; }
void mcu_write32(uint32_t address, uint32_t value) { *(volatile uint32_t *)(uintptr_t)address = value; }

static uint32_t boot_read(void *unused, uint32_t address)
{
    (void)unused;
    return mcu_read32(address);
}

static void boot_write(void *unused, uint32_t address, uint32_t value)
{
    (void)unused;
    mcu_write32(address, value);
}

static bool boot_reg_read(void *unused, uint8_t address, uint8_t command,
                          uint8_t *bytes, unsigned count)
{
    (void)unused;
    return g1_regulator_read(address, command, (uint32_t)(uintptr_t)bytes, (uint8_t)count) == 1u;
}

static bool boot_reg_write(void *unused, uint8_t address, uint8_t command,
                           const uint8_t *bytes, unsigned count)
{
    (void)unused;
    return g1_regulator_write(address, command, (uint32_t)(uintptr_t)bytes,
                              (uint8_t)count) == 1u;
}

static void boot_delay(void *unused, unsigned count)
{
    (void)unused;
    if (count == 2u) g1_wait_timer0_ticks(2u);
    else g1_spin_delay(count);
}

void full_target_boot_io(struct boot_io *io)
{
    io->context = 0;
    io->read32 = boot_read;
    io->write32 = boot_write;
    io->regulator_read = boot_reg_read;
    io->regulator_write = boot_reg_write;
    io->delay = boot_delay;
}
