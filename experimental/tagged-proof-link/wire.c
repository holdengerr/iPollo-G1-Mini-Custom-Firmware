#include "link.h"

/* Version 1. Type uniquely implies length. Multi-byte integers are big endian. */
size_t gl_size(uint8_t kind)
{
    if (kind == GL_JOB) return GL_JOB_SIZE;
    if (kind == GL_PROOF) return GL_RESULT_SIZE;
    if (kind == GL_STARTED || kind == GL_ACK) return GL_META;
    return 0;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

uint16_t gl_crc(const uint8_t *p, size_t n)
{
    /* Same byte-fold CCITT transition as perf-engine, initial value zero. */
    uint32_t crc = 0;
    for (size_t i = 0; i < n; ++i) {
        uint32_t x = (crc >> 8) ^ p[i];
        x ^= x >> 4;
        crc = (uint16_t)((crc << 8) ^ (x << 12) ^ (x << 5) ^ x);
    }
    return (uint16_t)crc;
}

static bool good_crc(const uint8_t *p, size_t n)
{
    return gl_crc(p + 2, n - 4) == ((uint16_t)p[n - 2] << 8 | p[n - 1]);
}

bool gl_inner(const uint8_t *p, size_t n)
{
    return p && (n == GL_WORK || n == GL_RESULT) && p[0] == 0xff && p[1] == 0x55 &&
           p[2] == (n == GL_WORK ? 0 : 4) && p[3] == 0 && good_crc(p, n);
}

void gl_write(uint8_t *out, uint8_t kind, uint8_t verdict, uint32_t session,
              uint32_t job, uint32_t id, const uint8_t *data)
{
    size_t n = gl_size(kind);
    if (!n || !out || (n != GL_META && !data)) return;
    out[0] = 0xc3;
    out[1] = 0x71;
    out[2] = kind;
    out[3] = verdict;
    put32(out + 4, session);
    put32(out + 8, job);
    put32(out + 12, id);
    for (size_t i = 0; i < n - GL_META; ++i) out[16 + i] = data[i];
    uint16_t crc = gl_crc(out + 2, n - 4);
    out[n - 2] = (uint8_t)(crc >> 8);
    out[n - 1] = (uint8_t)crc;
}

bool gl_read(const uint8_t *p, size_t n, struct gl_frame *f)
{
    if (!p || !f || n < GL_META || p[0] != 0xc3 || p[1] != 0x71 ||
        gl_size(p[2]) != n || !good_crc(p, n)) return false;
    f->kind = p[2];
    f->verdict = p[3];
    f->session = get32(p + 4);
    f->job = get32(p + 8);
    f->id = get32(p + 12);
    f->data = p + 16;
    if (!f->session || !f->job || !f->id) return false;
    if (f->kind == GL_ACK) return f->verdict >= GL_ADMITTED && f->verdict <= GL_DUP;
    if (f->verdict) return false;
    return f->kind == GL_PROOF || f->id <= f->job; /* id is cutoff on work and start */
}
