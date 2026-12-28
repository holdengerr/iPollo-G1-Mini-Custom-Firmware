#ifndef G1MINI_RECONSTRUCTION_MCU_IO_H
#define G1MINI_RECONSTRUCTION_MCU_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Target register and RAM I/O. The host fixture lives outside this directory. */
extern uint8_t mcu_read8(uint32_t address);
extern uint16_t mcu_read16(uint32_t address);
extern uint32_t mcu_read32(uint32_t address);
extern void mcu_write8(uint32_t address, uint8_t value);
extern void mcu_write16(uint32_t address, uint16_t value);
extern void mcu_write32(uint32_t address, uint32_t value);

uint32_t mcu_read_csr(uint16_t number);
void mcu_set_csr_bits(uint16_t number, uint32_t bits);
void mcu_clear_csr_bits(uint16_t number, uint32_t bits);
_Noreturn void mcu_transfer_to(uint32_t program_counter);

#endif
