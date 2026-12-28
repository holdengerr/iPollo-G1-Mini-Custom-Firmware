"""Apply only to the isolated direct G22 calibration source."""
from hashlib import sha256


def guarded(data):
    if sha256(data).hexdigest() != "fc831e04a2e911da33509753ba5ce8d20ecf8760a91898383aeb687ec2d9363e":
        raise ValueError("unexpected calibration source")
    source = data.decode()
    old = """    uint32_t value = g1_sensor_convert(samples - mcu_read32(SENSOR_SHARED_BASELINE));
    mcu_write32(control, 5);
    value -= 10u * mcu_read8(trim);
    value += 10u * mcu_read8(trim + 1u);
    return pack_four_decimal_digits(value);"""
    new = """    /* Eight 10-bit calibration reads minus 4096, stored modulo 2^32.
     * Recover their sum without treating a negative baseline as a fault.
     * Delta 1772 is the first nonnegative input to the final unsigned cast. */
    uint32_t bias = mcu_read32(SENSOR_SHARED_BASELINE) + 4096u;
    bool valid = bias <= 8184u && samples + 4096u >= bias + 1772u;
    uint32_t delta = valid ? samples + 4096u - bias : 1772u;
    uint32_t value = g1_sensor_convert(delta);
    mcu_write32(control, 5);
    uint32_t subtract = 10u * mcu_read8(trim);
    uint32_t add = 10u * mcu_read8(trim + 1u);
    if (!valid || value + add < subtract) return UINT16_MAX;
    value = value + add - subtract;
    return value <= 9999u ? pack_four_decimal_digits(value) : UINT16_MAX;"""
    if source.count(old)!=1:
        raise ValueError("calibration anchor mismatch")
    return source.replace(old,new).encode()
