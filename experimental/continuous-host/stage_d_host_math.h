#ifndef G1_STAGE_D_HOST_MATH_H
#define G1_STAGE_D_HOST_MATH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
void g1_blake2b256(const uint8_t *, size_t, uint8_t [32]);
bool g1_stage_d_cycle(const uint8_t work[260], const uint8_t result[186]);
#endif
