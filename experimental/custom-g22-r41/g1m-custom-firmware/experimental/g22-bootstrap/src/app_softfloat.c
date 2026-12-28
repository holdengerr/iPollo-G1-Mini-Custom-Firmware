#include "app_softfloat.h"

#include <stdbool.h>

#define F64_SIGN        UINT64_C(0x8000000000000000)
#define F64_INFINITY    UINT64_C(0x7ff0000000000000)
#define F64_QUIET_BIT   UINT64_C(0x0008000000000000)
#define F64_FRACTION    UINT64_C(0x000fffffffffffff)
#define F64_HIDDEN_BIT  (UINT64_C(1) << 52)
#define F64_EXP_BIAS    1023
#define F64_EXP_MIN     (-1022)
#define F64_EXP_MAX     1023
#define F64_ROUND_BITS  3u

struct finite64 {
    uint64_t significand;
    int exponent;
};

struct product_words {
    uint64_t low;
    uint64_t high;
};

static uint64_t pair32(uint32_t low, uint32_t high)
{
    return ((uint64_t)high << 32) | low;
}

/* Saved 0x24278. The conditional uses raw bit 5, and RV32 masks shifts to 5 bits. */
uint64_t g1_soft_shl64(uint64_t value, uint32_t count)
{
    const uint32_t low = (uint32_t)value;
    const uint32_t high = (uint32_t)(value >> 32);
    const uint32_t distance = count & 31u;

    if ((count & 32u) != 0u)
        return pair32(0, low << distance);
    if (count == 0u)
        return value;
    return pair32(low << distance, (high << distance) | (low >> ((32u - distance) & 31u)));
}

/* Saved 0x244a8. A raw nonzero multiple of 64 reaches the merge with distance zero. */
uint64_t g1_soft_shr64(uint64_t value, uint32_t count)
{
    const uint32_t low = (uint32_t)value;
    const uint32_t high = (uint32_t)(value >> 32);
    const uint32_t distance = count & 31u;

    if ((count & 32u) != 0u)
        return high >> distance;
    if (count == 0u)
        return value;
    return pair32((low >> distance) | (high << ((32u - distance) & 31u)), high >> distance);
}

/* Used only for nonzero operands. */
static unsigned highest_bit32(uint32_t value)
{
    unsigned bit = 0;
    while (value > 1u) {
        value >>= 1;
        ++bit;
    }
    return bit;
}

/* Saved 0x242ac. Special encodings, including signaling NaNs, keep their payload. */
uint64_t g1_soft_f32_to_f64(uint32_t value)
{
    const uint64_t sign = (uint64_t)(value >> 31) << 63;
    const unsigned exponent = (value >> 23) & 0xffu;
    const uint32_t fraction = value & UINT32_C(0x007fffff);

    if (exponent == 0xffu)
        return sign | F64_INFINITY | ((uint64_t)fraction << 29);
    if (exponent != 0u)
        return sign | ((uint64_t)(exponent + 896u) << 52) | ((uint64_t)fraction << 29);
    if (fraction == 0u)
        return sign;

    const unsigned bit = highest_bit32(fraction);
    const uint64_t significand = g1_soft_shl64(fraction, 52u - bit);
    return sign | ((uint64_t)(bit + 874u) << 52) | (significand & F64_FRACTION);
}

/* Saved 0x24398. Negative encodings return zero. Positive overflow saturates. */
uint32_t g1_soft_f64_to_u32(uint64_t value)
{
    const unsigned exponent = (unsigned)((value >> 52) & 0x7ffu);

    if ((value & F64_SIGN) != 0 || exponent < 1023u)
        return 0;
    if (exponent > 1054u)
        return UINT32_MAX;

    return (uint32_t)g1_soft_shr64((value & F64_FRACTION) | F64_HIDDEN_BIT, 1075u - exponent);
}

/* Saved 0x243e8. Round an inexact integer to nearest, with ties to even. */
uint32_t g1_soft_u32_to_f32(uint32_t value)
{
    if (value == 0u)
        return 0u;

    unsigned bit = highest_bit32(value);
    uint32_t significand;
    if (bit <= 23u) {
        significand = value << (23u - bit);
    } else {
        const unsigned distance = bit - 23u;
        const uint32_t halfway = UINT32_C(1) << (distance - 1u);
        const uint32_t discarded = value & ((halfway << 1) - 1u);

        significand = value >> distance;
        if (discarded > halfway || (discarded == halfway && (significand & 1u) != 0u))
            ++significand;
        if (significand == (UINT32_C(1) << 24)) {
            significand >>= 1;
            ++bit;
        }
    }
    return ((bit + 127u) << 23) | (significand & UINT32_C(0x007fffff));
}

static struct finite64 unpack_finite(uint64_t magnitude)
{
    const unsigned field = (unsigned)(magnitude >> 52);
    const uint64_t fraction = magnitude & F64_FRACTION;

    if (field == 0u)
        return (struct finite64){fraction, F64_EXP_MIN};
    return (struct finite64){fraction | F64_HIDDEN_BIT, (int)field - F64_EXP_BIAS};
}

/* Shift out the low bits and preserve their nonzero state in the last bit. */
static uint64_t shift_right_sticky(uint64_t value, unsigned distance)
{
    if (distance == 0u)
        return value;
    if (distance >= 64u)
        return value != 0u;

    const uint64_t mask = (UINT64_C(1) << distance) - 1u;
    return (value >> distance) | ((value & mask) != 0u);
}

/* The high part of extended contains the candidate significand. The bottom
 * three bits are the guard, round and sticky bits. */
static uint64_t pack_rounded(uint64_t sign, int exponent, uint64_t extended)
{
    const uint64_t hidden = F64_HIDDEN_BIT << F64_ROUND_BITS;
    if (extended >= (hidden << 1)) {
        extended = shift_right_sticky(extended, 1u);
        ++exponent;
    }
    while (extended < hidden && exponent > F64_EXP_MIN) {
        extended <<= 1;
        --exponent;
    }
    if (exponent < F64_EXP_MIN) {
        extended = shift_right_sticky(extended, (unsigned)(F64_EXP_MIN - exponent));
        exponent = F64_EXP_MIN;
    }

    uint64_t significand = extended >> F64_ROUND_BITS;
    const uint64_t discarded = extended & 7u;
    if (discarded > 4u || (discarded == 4u && (significand & 1u) != 0u))
        ++significand;
    if (significand == (F64_HIDDEN_BIT << 1)) {
        significand >>= 1;
        ++exponent;
    }
    if (exponent > F64_EXP_MAX)
        return sign | F64_INFINITY;
    if (significand < F64_HIDDEN_BIT)
        return sign | significand;
    return sign | ((uint64_t)(exponent + F64_EXP_BIAS) << 52) | (significand & F64_FRACTION);
}

/* Saved 0x23ce0. Handle NaNs before ordering the finite magnitudes so the
 * firmware's left-operand priority is preserved. */
uint64_t g1_soft_f64_add(uint64_t left, uint64_t right)
{
    uint64_t left_magnitude = left & ~F64_SIGN;
    uint64_t right_magnitude = right & ~F64_SIGN;
    const uint64_t different_sign = (left ^ right) & F64_SIGN;

    if (left_magnitude > F64_INFINITY)
        return left | F64_QUIET_BIT;
    if (right_magnitude > F64_INFINITY)
        return right | F64_QUIET_BIT;
    if (left_magnitude == right_magnitude && different_sign != 0u) {
        if (left_magnitude == F64_INFINITY)
            return F64_INFINITY | F64_QUIET_BIT;
        return 0u;
    }
    if (left_magnitude == F64_INFINITY || right_magnitude == 0u)
        return left;
    if (right_magnitude == F64_INFINITY || left_magnitude == 0u)
        return right;

    uint64_t sign = left & F64_SIGN;
    if (right_magnitude > left_magnitude) {
        const uint64_t swap = left_magnitude;
        left_magnitude = right_magnitude;
        right_magnitude = swap;
        sign = right & F64_SIGN;
    }

    const struct finite64 large = unpack_finite(left_magnitude);
    const struct finite64 small = unpack_finite(right_magnitude);
    const unsigned distance = (unsigned)(large.exponent - small.exponent);
    const uint64_t large_extended = large.significand << F64_ROUND_BITS;
    const uint64_t small_extended = shift_right_sticky(small.significand << F64_ROUND_BITS,
                                                        distance);
    const uint64_t result = different_sign ? large_extended - small_extended
                                           : large_extended + small_extended;
    return pack_rounded(sign, large.exponent, result);
}

/* Normalize a nonzero finite product operand, including a subnormal. */
static struct finite64 normalize_finite(struct finite64 value)
{
    while (value.significand < F64_HIDDEN_BIT) {
        value.significand <<= 1;
        --value.exponent;
    }
    return value;
}

/* Four 32-by-32 partial products cover the 106-bit significand product. */
static struct product_words multiply_words(uint64_t left, uint64_t right)
{
    const uint64_t low = (uint64_t)(uint32_t)left * (uint32_t)right;
    const uint64_t cross_left = (left >> 32) * (uint32_t)right;
    const uint64_t cross_right = (uint32_t)left * (right >> 32);
    const uint64_t cross = (low >> 32) + (uint32_t)cross_left + (uint32_t)cross_right;

    return (struct product_words){
        (cross << 32) | (uint32_t)low,
        (left >> 32) * (right >> 32) + (cross_left >> 32) + (cross_right >> 32) + (cross >> 32),
    };
}

/* Saved 0x244e4. Use full integer precision until the single rounding step. */
uint64_t g1_soft_f64_mul(uint64_t left, uint64_t right)
{
    const uint64_t left_magnitude = left & ~F64_SIGN;
    const uint64_t right_magnitude = right & ~F64_SIGN;
    const uint64_t sign = (left ^ right) & F64_SIGN;

    if (left_magnitude > F64_INFINITY)
        return left | F64_QUIET_BIT;
    if (right_magnitude > F64_INFINITY)
        return right | F64_QUIET_BIT;
    if (left_magnitude == F64_INFINITY || right_magnitude == F64_INFINITY) {
        if (left_magnitude == 0u || right_magnitude == 0u)
            return F64_INFINITY | F64_QUIET_BIT;
        return sign | F64_INFINITY;
    }
    if (left_magnitude == 0u || right_magnitude == 0u)
        return sign;

    const struct finite64 a = normalize_finite(unpack_finite(left_magnitude));
    const struct finite64 b = normalize_finite(unpack_finite(right_magnitude));
    const struct product_words product = multiply_words(a.significand, b.significand);
    const bool extra_bit = (product.high & (UINT64_C(1) << 41)) != 0u;
    const unsigned distance = extra_bit ? 50u : 49u;
    const uint64_t mask = (UINT64_C(1) << distance) - 1u;
    const uint64_t extended = (product.high << (64u - distance)) | (product.low >> distance)
                              | ((product.low & mask) != 0u);
    return pack_rounded(sign, a.exponent + b.exponent + (int)extra_bit, extended);
}
