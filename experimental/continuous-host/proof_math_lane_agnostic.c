/* Fixed-output BLAKE2b and the documented Grin Cuckatoo32 proof predicate. */
#include "stage_d_host_math.h"
#include <string.h>

static const uint64_t iv[8] = {
    UINT64_C(0x6a09e667f3bcc908), UINT64_C(0xbb67ae8584caa73b),
    UINT64_C(0x3c6ef372fe94f82b), UINT64_C(0xa54ff53a5f1d36f1),
    UINT64_C(0x510e527fade682d1), UINT64_C(0x9b05688c2b3e6c1f),
    UINT64_C(0x1f83d9abfb41bd6b), UINT64_C(0x5be0cd19137e2179),
};
static const uint8_t schedule[10][16] = {
    {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15},
    {14,10,4,8,9,15,13,6,1,12,0,2,11,7,5,3},
    {11,8,12,0,5,2,15,13,10,14,3,6,7,1,9,4},
    {7,9,3,1,13,12,11,14,2,6,5,10,4,0,15,8},
    {9,0,5,7,2,4,10,15,14,1,11,12,6,8,3,13},
    {2,12,6,10,0,11,8,3,4,13,7,5,15,14,1,9},
    {12,5,1,15,14,13,4,10,0,7,6,3,9,2,8,11},
    {13,11,7,14,12,1,3,9,5,0,15,4,8,6,2,10},
    {6,15,14,9,11,3,0,8,12,2,13,7,1,4,10,5},
    {10,2,8,4,7,6,1,5,15,11,9,14,3,12,13,0},
};

static uint64_t little64(const uint8_t *p)
{
    uint64_t result = 0;
    for (unsigned i = 0; i < 8; ++i)
        result |= (uint64_t)p[i] << (i * 8);
    return result;
}

static uint32_t big32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint64_t right(uint64_t a, unsigned n) { return (a >> n) | (a << (64 - n)); }

static void mix(uint64_t *v, unsigned a, unsigned b, unsigned c, unsigned d, uint64_t x, uint64_t y)
{
    v[a] += v[b] + x;
    v[d] = right(v[d] ^ v[a], 32);
    v[c] += v[d];
    v[b] = right(v[b] ^ v[c], 24);
    v[a] += v[b] + y;
    v[d] = right(v[d] ^ v[a], 16);
    v[c] += v[d];
    v[b] = right(v[b] ^ v[c], 63);
}

static void compress(uint64_t h[8], const uint8_t block[128], uint64_t count, bool final)
{
    uint64_t v[16], m[16];
    memcpy(v, h, 64);
    memcpy(v + 8, iv, 64);
    v[12] ^= count;
    if (final)
        v[14] = ~v[14];
    for (unsigned i = 0; i < 16; ++i)
        m[i] = little64(block + 8 * i);
    for (unsigned round = 0; round < 12; ++round) {
        const uint8_t *s = schedule[round % 10];
        mix(v,0,4,8,12,m[s[0]],m[s[1]]);
        mix(v,1,5,9,13,m[s[2]],m[s[3]]);
        mix(v,2,6,10,14,m[s[4]],m[s[5]]);
        mix(v,3,7,11,15,m[s[6]],m[s[7]]);
        mix(v,0,5,10,15,m[s[8]],m[s[9]]);
        mix(v,1,6,11,12,m[s[10]],m[s[11]]);
        mix(v,2,7,8,13,m[s[12]],m[s[13]]);
        mix(v,3,4,9,14,m[s[14]],m[s[15]]);
    }
    for (unsigned i = 0; i < 8; ++i)
        h[i] ^= v[i] ^ v[i + 8];
}

void g1_blake2b256(const uint8_t *input, size_t size, uint8_t output[32])
{
    uint64_t h[8], offset = 0;
    uint8_t last[128] = {0};
    memcpy(h, iv, 64);
    h[0] ^= UINT64_C(0x01010020);
    while (size > 128) {
        offset += 128;
        compress(h, input, offset, false);
        input += 128;
        size -= 128;
    }
    memcpy(last, input, size);
    compress(h, last, offset + size, true);
    for (unsigned i = 0; i < 32; ++i)
        output[i] = (uint8_t)(h[i / 8] >> (8 * (i % 8)));
}

static void sip_round(uint64_t *a, uint64_t *b, uint64_t *c, uint64_t *d)
{
    *a += *b;
    *c += *d;
    *b = right(*b, 51) ^ *a;
    *d = right(*d, 48) ^ *c;
    *a = right(*a, 32);
    *c += *b;
    *a += *d;
    *b = right(*b, 47) ^ *c;
    *d = right(*d, 43) ^ *a;
    *c = right(*c, 32);
}

static uint32_t endpoint(const uint8_t key[32], uint64_t word)
{
    uint64_t a = little64(key), b = little64(key + 8), c = little64(key + 16), d = little64(key + 24);
    d ^= word;
    for (unsigned i = 0; i < 2; ++i)
        sip_round(&a, &b, &c, &d);
    a ^= word;
    c ^= 0xff;
    for (unsigned i = 0; i < 4; ++i)
        sip_round(&a, &b, &c, &d);
    return (uint32_t)(a ^ b ^ c ^ d);
}

bool g1_stage_d_cycle(const uint8_t work[260], const uint8_t result[186])
{
    unsigned work_lane = (work[244] >> 4) & 3u;
    unsigned result_lane = (result[6] >> 4) & 3u;
    if (work_lane == 0u || result_lane != work_lane)
        return false;
    uint8_t header[246], key[32];
    memcpy(header, work + 4, 238);
    memcpy(header + 238, result + 4, 8);
    g1_blake2b256(header, sizeof(header), key);
    uint32_t ends[42][2], previous = 0;
    unsigned links[42][2];
    for (unsigned i = 0; i < 42; ++i) {
        uint32_t edge = big32(result + 12 + 4 * i);
        if (i && edge <= previous)
            return false;
        previous = edge;
        for (unsigned side = 0; side < 2; ++side)
            ends[i][side] = endpoint(key, (uint64_t)edge * 2 + side);
    }
    for (unsigned i = 0; i < 42; ++i)
        for (unsigned side = 0; side < 2; ++side) {
            unsigned match = 42;
            for (unsigned j = 0; j < 42; ++j) {
                if (i == j || (ends[i][side] >> 1) != (ends[j][side] >> 1))
                    continue;
                if (match != 42 || (ends[i][side] & 1u) == (ends[j][side] & 1u))
                    return false;
                match = j;
            }
            if (match == 42)
                return false;
            links[i][side] = match;
        }
    unsigned current = 0, side = 0;
    uint64_t visited = 0;
    for (unsigned steps = 0; steps < 42; ++steps) {
        uint64_t bit = UINT64_C(1) << current;
        if (visited & bit)
            return false;
        visited |= bit;
        current = links[current][side];
        side ^= 1;
    }
    return current == 0;
}
