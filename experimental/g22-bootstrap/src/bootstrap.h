#ifndef G1_FULL_BOOTSTRAP_H
#define G1_FULL_BOOTSTRAP_H
#include <stdbool.h>
#include <stdint.h>

enum boot_result {
    BOOT_OK, BOOT_BAD_IO, BOOT_REGULATOR_BUS, BOOT_REGULATOR_VERIFY,
    BOOT_ADC_READ, BOOT_CLOCK_READBACK
};

struct boot_io {
    void *context;
    uint32_t (*read32)(void *, uint32_t);
    void (*write32)(void *, uint32_t, uint32_t);
    bool (*regulator_read)(void *, uint8_t, uint8_t, uint8_t *, unsigned);
    bool (*regulator_write)(void *, uint8_t, uint8_t, const uint8_t *, unsigned);
    void (*delay)(void *, unsigned);
};

struct boot_observation {
    uint16_t rail_setpoint_a;
    uint16_t rail_setpoint_b;
    uint32_t primary_scalar;
    uint32_t secondary_scalar;
    uint32_t adc_baseline;
    uint8_t trims[4];
    uint8_t regulator_family; /* 0xc0, 0xb4, or 0x60 fallback */
    bool final_rail_write_readback_qualified;
};

enum boot_result full_bootstrap_rails_clocks_adc(const struct boot_io *,
                                                 struct boot_observation *);

#endif
