#include "firmware.h"
#include "app_softfloat.h"

/* Existing clock/logger boundaries plus the reconstructed controller transaction. */

enum {
    CLOCK_SCALAR = 0x6fdc,
    SENSOR_SHARED_BASELINE = 0x6fe0,
    SENSOR_OTHER_WORD = 0x6fe4,
    SENSOR_TRIMS = 0x6fe8,
    ADC_FIRST = 0x41200000,
    ADC_SECOND = 0x41200020
};

/* Four startup samples accumulate into SRAM, as opposed to the runtime stack sum. */
static void add_calibration_samples(uint32_t control)
{
    mcu_write32(control, 2);
    g1_spin_delay(100);
    for (unsigned index = 0; index < 4; ++index) {
        uint32_t sample = mcu_read32(control + 0x10u) & 0x3ffu;
        uint32_t baseline = mcu_read32(SENSOR_SHARED_BASELINE);
        mcu_write32(SENSOR_SHARED_BASELINE, baseline + sample);
        g1_spin_delay(50);
    }
    mcu_write32(control, 5);
    mcu_write32(SENSOR_SHARED_BASELINE, mcu_read32(SENSOR_SHARED_BASELINE) - 0x800u);
}

void g1_initialize_adc_baseline(void) /* 0x2311c..0x23260 */
{
    mcu_write32(SENSOR_SHARED_BASELINE, 0);
    add_calibration_samples(ADC_FIRST);
    mcu_write32(SENSOR_OTHER_WORD, 0);
    /* 0x23214 reuses 0x6fe0 even after separately zeroing 0x6fe4. */
    add_calibration_samples(ADC_SECOND);
}

static void clear_trim_bytes(void)
{
    mcu_write8(SENSOR_TRIMS + 3u, 0);
    mcu_write8(SENSOR_TRIMS + 2u, 0);
    mcu_write8(SENSOR_TRIMS + 1u, 0);
    mcu_write8(SENSOR_TRIMS, 0);
}

/* Post-read logic immediately following the callee at 0x2327c. */
void g1_validate_adc_trims(uint8_t read_status)
{
    if (read_status == 1) {
        g1_debug_u32(0x3680, mcu_read8(SENSOR_TRIMS));
        g1_debug_u32(0x3693, mcu_read8(SENSOR_TRIMS + 1u));
        g1_debug_u32(0x3693, mcu_read8(SENSOR_TRIMS + 2u));
        g1_debug_u32(0x3697, mcu_read8(SENSOR_TRIMS + 3u));
        if (mcu_read8(SENSOR_TRIMS) > 0x50 || mcu_read8(SENSOR_TRIMS + 3u) > 0x50) {
            clear_trim_bytes();
        }
    } else {
        clear_trim_bytes();
    }
}

/* 0x2309c. scratch_address is the caller's architectural stack byte at sp+0x17. */
void g1_clock_adc_startup(uint32_t default_scalar, uint32_t scratch_address)
{
    mcu_write32(CLOCK_SCALAR, default_scalar); /* stock 0x96, local 2100 0xaf */
    uint8_t status = g1_regulator_read_retry(0xa0, 5, scratch_address, 1);
    if (status == 1 && mcu_read8(scratch_address) == 0) {
        mcu_write32(CLOCK_SCALAR, 0x87);
    }
    g1_program_clock_scalars();
    g1_initialize_adc_baseline();
    status = g1_regulator_read_retry(0xa0, 0, SENSOR_TRIMS, 4);
    g1_validate_adc_trims(status);
}

/* Construct binary64 literals in registers so this first-executable image
 * never performs an unqualified data load from its executable region. */
__attribute__((noipa)) static uint64_t decimal_bits(uint32_t high, uint32_t low)
{
    return ((uint64_t)high << 32) | low;
}

/* 0x243e8, 0x242ac, 0x244e4, 0x23ce0, 0x244e4, 0x24398. */
uint32_t g1_sensor_convert(uint32_t delta)
{
    const uint64_t rounded_input = g1_soft_f32_to_f64(g1_soft_u32_to_f32(delta));
    const uint64_t scaled = g1_soft_f64_mul(rounded_input,
                                            decimal_bits(0x3fb8ff97u, 0x2474538fu));
    const uint64_t shifted = g1_soft_f64_add(scaled,
                                              decimal_bits(0xc065a000u, 0u));
    const uint64_t tenths = g1_soft_f64_mul(shifted,
                                            decimal_bits(0x40240000u, 0u));
    return g1_soft_f64_to_u32(tenths);
}

static uint16_t pack_four_decimal_digits(uint32_t value)
{
    return (uint16_t)(((value / 1000u) % 10u) << 12 |
                      ((value / 100u) % 10u) << 8 |
                      ((value / 10u) % 10u) << 4 |
                      value % 10u);
}

static uint16_t sample_sensor_bcd(uint32_t control, uint32_t trim)
{
    mcu_write32(control, 0);
    mcu_write32(control + 0x14u, 0);
    g1_spin_delay(100);
    uint32_t samples = 0;
    for (unsigned index = 0; index < 4; ++index) {
        samples += mcu_read32(control + 0x10u) & 0x3ffu;
        g1_spin_delay(50);
    }
    uint32_t value = g1_sensor_convert(samples - mcu_read32(SENSOR_SHARED_BASELINE));
    mcu_write32(control, 5);
    value -= 10u * mcu_read8(trim);
    value += 10u * mcu_read8(trim + 1u);
    return pack_four_decimal_digits(value);
}

uint16_t g1_sample_sensor0_bcd(void) /* 0x234c4 */
{
    return sample_sensor_bcd(ADC_FIRST, SENSOR_TRIMS);
}

uint16_t g1_sample_sensor1_bcd(void) /* 0x23674 */
{
    return sample_sensor_bcd(ADC_SECOND, SENSOR_TRIMS + 2u);
}
