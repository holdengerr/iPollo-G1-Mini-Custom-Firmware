#include "bootstrap.h"

/* This is a source-owned, bounded readback gate for the c0 page-1 core rail.
 * The original G-2.54 maintenance path reads c0:8b on page 1 and treats a
 * reading more than ten raw units below its configured target as low. The
 * existing Linux bridge guard separately accepts only 950..1150 raw units.
 * These units are bridge-reported candidates, not electrical measurements. */
bool source_core_rail_guard(const struct boot_io *io,
                            const struct boot_observation *observation)
{
    if (!io || !observation || !io->regulator_read ||
        !io->regulator_write || !io->delay ||
        observation->regulator_family != 0xc0u)
        return false;

    const uint16_t target = observation->rail_setpoint_b;
    if (target != 0x0424u && target != 0x03d4u)
        return false;

    const uint8_t page_one = 1u;
    if (!io->regulator_write(io->context, 0xc0u, 0u, &page_one, 1u))
        return false;

    unsigned consecutive = 0;
    for (unsigned attempt = 0; attempt < 8u; ++attempt) {
        uint8_t bytes[2] = {0, 0};
        const bool read_ok = io->regulator_read(io->context, 0xc0u, 0x8bu,
                                                bytes, 2u);
        const uint16_t raw = (uint16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
        const bool in_range = read_ok && raw >= 950u && raw <= 1150u &&
                              (uint32_t)raw + 10u >= target;
        consecutive = in_range ? consecutive + 1u : 0u;
        if (consecutive == 2u)
            return true;
        if (attempt != 7u)
            io->delay(io->context, 2u);
    }
    return false;
}
