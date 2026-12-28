#include "bootstrap.h"

enum {
    CLOCK_PRIMARY_GATE = 0x40000100u, CLOCK_PRIMARY_CTRL = 0x40000104u,
    CLOCK_PRIMARY_SCALAR = 0x40000108u, CLOCK_SECONDARY_GATE = 0x40000118u,
    CLOCK_SECONDARY_CTRL = 0x4000011cu, CLOCK_SECONDARY_SCALAR = 0x40000120u,
    ADC0 = 0x41200000u, ADC1 = 0x41200020u
};

static bool wr(const struct boot_io *io, uint8_t addr, uint8_t cmd, uint16_t value, unsigned size)
{
    uint8_t bytes[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (io->regulator_write(io->context, addr, cmd, bytes, size)) return true;
        io->delay(io->context, 2);
    }
    return false;
}

static bool rd(const struct boot_io *io, uint8_t addr, uint8_t cmd, uint8_t *bytes, unsigned size)
{
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (io->regulator_read(io->context, addr, cmd, bytes, size)) return true;
        io->delay(io->context, 2);
    }
    return false;
}

static bool verify_limit(const struct boot_io *io, uint8_t addr, uint16_t limit, bool pause)
{
    uint8_t observed[2];
    for (unsigned mismatch = 0; mismatch < 4; ++mismatch) {
        if (!wr(io, addr, 0x40u, limit, 2)) return false;
        if (pause) io->delay(io->context, 2);
        if (!rd(io, addr, 0x40u, observed, 2)) return false;
        if (((uint16_t)observed[1] << 8 | observed[0]) == limit) return true;
    }
    return false;
}

static enum boot_result program_rails(const struct boot_io *io, struct boot_observation *out)
{
    uint8_t board = 0xff;
    bool low_board = rd(io, 0xa0u, 4u, &board, 1) && board == 0;
    out->rail_setpoint_a = low_board ? 0x03ebu : 0x043du;
    out->rail_setpoint_b = low_board ? 0x03d4u : 0x0424u;
    out->final_rail_write_readback_qualified = false;

    if (wr(io, 0xc0u, 0u, 0u, 1)) {
        out->regulator_family = 0xc0u;
        if (!verify_limit(io, 0xc0u, 0x0708u, false) ||
            !wr(io, 0xc0u, 0x24u, 0x05c8u, 2) ||
            !wr(io, 0xc0u, 0x21u, 0x05c8u, 2) ||
            !wr(io, 0xc0u, 0u, 1u, 1) ||
            !verify_limit(io, 0xc0u, 0x0578u, true) ||
            !wr(io, 0xc0u, 0x24u, 0x044cu, 2) ||
            !wr(io, 0xc0u, 0x21u, out->rail_setpoint_b, 2))
            return BOOT_REGULATOR_VERIFY;
        return BOOT_OK;
    }
    if (wr(io, 0xb4u, 0u, 0u, 1)) {
        out->regulator_family = 0xb4u;
        if (!wr(io, 0xb4u, 0x47u, 0u, 1) ||
            !verify_limit(io, 0xb4u, 0x0533u, true) ||
            !wr(io, 0xb4u, 0x24u, 0x0466u, 2) ||
            !wr(io, 0xb4u, 0x42u, 0x0466u, 2) ||
            !wr(io, 0xb4u, 0x21u, out->rail_setpoint_a, 2))
            return BOOT_REGULATOR_VERIFY;
        return BOOT_OK;
    }
    out->regulator_family = 0x60u;
    if (!wr(io, 0x62u, 0x21u, 0x02e4u, 2) ||
        !wr(io, 0x60u, 0xf8u, 0x40u, 1) ||
        !wr(io, 0x60u, 0x29u, 0x029bu, 2) ||
        !wr(io, 0x60u, 0x21u, 0x0212u, 2))
        return BOOT_REGULATOR_BUS;
    return BOOT_OK;
}

static uint32_t adc_calibrate(const struct boot_io *io, uint32_t base, uint32_t prior)
{
    io->write32(io->context, base, 2u);
    io->delay(io->context, 100u);
    uint32_t sum = prior;
    for (unsigned i = 0; i < 4; ++i) {
        sum += io->read32(io->context, base + 0x10u) & 0x3ffu;
        io->delay(io->context, 50u);
    }
    io->write32(io->context, base, 5u);
    return sum - 0x800u;
}

enum boot_result full_bootstrap_rails_clocks_adc(const struct boot_io *io,
                                                 struct boot_observation *out)
{
    if (!io || !out || !io->read32 || !io->write32 || !io->regulator_read ||
        !io->regulator_write || !io->delay)
        return BOOT_BAD_IO;
    enum boot_result rail = program_rails(io, out);
    if (rail != BOOT_OK) return rail;
    uint8_t override = 0xff;
    out->primary_scalar = rd(io, 0xa0u, 5u, &override, 1) && override == 0 ? 0x87u : 0xafu;
    out->secondary_scalar = (out->primary_scalar * 18u) / 10u;
    io->write32(io->context, CLOCK_PRIMARY_GATE, 0x10001u);
    io->write32(io->context, CLOCK_PRIMARY_CTRL, 0x33000000u);
    io->write32(io->context, CLOCK_PRIMARY_SCALAR, out->primary_scalar);
    io->write32(io->context, CLOCK_SECONDARY_GATE, 0x10001u);
    io->write32(io->context, CLOCK_SECONDARY_CTRL, 0x33000000u);
    io->write32(io->context, CLOCK_SECONDARY_SCALAR, out->secondary_scalar);
    if (io->read32(io->context, CLOCK_PRIMARY_SCALAR) != out->primary_scalar ||
        io->read32(io->context, CLOCK_SECONDARY_SCALAR) != out->secondary_scalar)
        return BOOT_CLOCK_READBACK;
    uint32_t baseline = adc_calibrate(io, ADC0, 0);
    baseline = adc_calibrate(io, ADC1, baseline);
    out->adc_baseline = baseline;
    for (unsigned i = 0; i < 4; ++i) out->trims[i] = 0;
    if (!rd(io, 0xa0u, 0u, out->trims, 4) ||
        out->trims[0] > 0x50u || out->trims[3] > 0x50u)
        for (unsigned i = 0; i < 4; ++i) out->trims[i] = 0;
    return BOOT_OK;
}
