#include "rail_probe.h"

uint32_t g1_c0_page1_raw_word(const struct boot_io *io)
{
    if (!io || !io->regulator_read) return 0x6aff0004u;
    uint8_t raw[2] = {0, 0};
    if (!io->regulator_read(io->context, 0xc0u, 0x8bu, raw, 2u))
        return 0x6aff0002u;
    return 0x6ac00000u | (uint32_t)raw[0] | ((uint32_t)raw[1] << 8);
}
