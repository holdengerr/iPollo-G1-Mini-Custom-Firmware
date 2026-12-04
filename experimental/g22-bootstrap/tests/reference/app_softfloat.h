#ifndef G1_RECONSTRUCTION_APP_SOFTFLOAT_H
#define G1_RECONSTRUCTION_APP_SOFTFLOAT_H

#include <stdint.h>

/* Floating inputs and results are unsigned IEEE binary32/binary64 bit patterns. */
uint64_t g1_soft_f64_add(uint64_t left, uint64_t right);
uint64_t g1_soft_f64_mul(uint64_t left, uint64_t right);
uint64_t g1_soft_f32_to_f64(uint32_t value);
uint32_t g1_soft_f64_to_u32(uint64_t value);
uint32_t g1_soft_u32_to_f32(uint32_t value);

/* Paired-RV32 shifts, including the original behavior for raw counts >=64. */
uint64_t g1_soft_shl64(uint64_t value, uint32_t count);
uint64_t g1_soft_shr64(uint64_t value, uint32_t count);

#endif
