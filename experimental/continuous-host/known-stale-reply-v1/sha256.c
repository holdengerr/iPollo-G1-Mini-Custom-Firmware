#include "sha256.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

struct sha256 {
    uint32_t h[8];
    uint64_t length;
    size_t used;
    unsigned char block[64];
};

static const uint32_t constants[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static uint32_t rotr(uint32_t v, unsigned n)
{
    return v >> n | v << (32 - n);
}

static void transform(struct sha256 *s)
{
    uint32_t w[64];
    for (unsigned i = 0; i < 16; ++i) {
        const unsigned char *p = s->block + i * 4;
        w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    for (unsigned i = 16; i < 64; ++i) {
        uint32_t x = w[i - 15], y = w[i - 2];
        w[i] = w[i - 16] + (rotr(x, 7) ^ rotr(x, 18) ^ (x >> 3)) +
            w[i - 7] + (rotr(y, 17) ^ rotr(y, 19) ^ (y >> 10));
    }

    uint32_t a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3];
    uint32_t e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t select = (e & f) ^ (~e & g);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t1 = h + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + select + constants[i] + w[i];
        uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + majority;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    uint32_t result[8] = {a, b, c, d, e, f, g, h};
    for (unsigned i = 0; i < 8; ++i)
        s->h[i] += result[i];
}

static struct sha256 initial(void)
{
    return (struct sha256){{0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
                            0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U}, 0, 0, {0}};
}

static void update(struct sha256 *s, const unsigned char *bytes, size_t count)
{
    s->length += count;
    while (count != 0) {
        size_t take = sizeof(s->block) - s->used;
        if (take > count)
            take = count;
        memcpy(s->block + s->used, bytes, take);
        s->used += take;
        bytes += take;
        count -= take;
        if (s->used == sizeof(s->block)) {
            transform(s);
            s->used = 0;
        }
    }
}

static void finish(struct sha256 *s, char out[65])
{
    static const char hex[] = "0123456789abcdef";
    uint64_t bits = s->length * 8U;
    unsigned char padding[64] = {0x80};
    size_t missing = s->used < 56 ? 56 - s->used : 120 - s->used;
    update(s, padding, missing);
    unsigned char length[8];
    for (unsigned i = 0; i < 8; ++i)
        length[7-i] = (unsigned char)(bits >> (8*i));
    update(s, length, sizeof(length));

    for (unsigned i = 0; i < 64; ++i)
        out[i] = hex[(s->h[i/8] >> (28-4*(i%8))) & 15U];
    out[64] = 0;
}

void g22_sha256(const void *data, size_t len, char out[65])
{
    struct sha256 state = initial();
    update(&state, data, len);
    finish(&state, out);
}

int g22_sha256_fd(int fd, char out[65])
{
    struct sha256 state = initial();
    unsigned char buf[4096];
    if (lseek(fd, 0, SEEK_SET) < 0)
        return -1;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return -1;
        if (n == 0)
            break;
        update(&state, buf, (size_t)n);
    }
    if (lseek(fd, 0, SEEK_SET) < 0)
        return -1;
    finish(&state, out);
    return 0;
}
