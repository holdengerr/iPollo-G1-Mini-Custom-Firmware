/* Synthetic open-drain slave with PEC. */
#include "pmbus.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct { uint32_t reg; int mode, bits, pull, idx, n; uint8_t sh, crc, cmd, out[8], in[8], page; int sda_stuck, scl_stuck, no_dev, flip; int commits; uint8_t last[8]; } s;
enum { IDLE, ADDR, CMD, DATA, SEND, OFF };
static uint8_t c8(uint8_t c, uint8_t b) { c ^= b; for (int i = 0; i < 8; i++) c = c & 0x80 ? c << 1 ^ 7 : c << 1; return c; }
static int scl(uint32_t v) { return v >> 18 & 1; }
static int sda(uint32_t v) { return (v >> 17 & 1) && !s.pull; }
static bool get(void *c, uint32_t *v) { (void)c; *v = (s.reg & ~6u) | (s.scl_stuck ? 0 : scl(s.reg) << 2) | (s.sda_stuck ? 0 : sda(s.reg) << 1); return true; }
static void load(void) { uint8_t c = s.crc; uint8_t d[8]; int n = 0;
    if (s.cmd == 0x98) d[n++] = 0x33; else if (s.cmd == 0) d[n++] = s.page; else if (s.cmd == 0x8b) { d[n++] = s.page ? 0x24 : 0; d[n++] = s.page ? 4 : 0; }
    else if (s.cmd == 0xad) { d[n++] = 4; d[n++] = 0; d[n++] = 0x28; d[n++] = 0xd2; d[n++] = 0x49; }
    for (int i = 0; i < n; i++) { s.out[i] = d[i]; c = c8(c, d[i]); } s.out[n] = c ^ s.flip; s.n = n + 1; s.idx = 0; }
static void bitout(void) { s.pull = s.idx < s.n && s.bits < 8 ? !(s.out[s.idx] >> (7 - s.bits) & 1) : 0; }
static unsigned drop, seed = 1;
static bool put(void *c, uint32_t v)
{
    seed = seed * 1103515245u + 12345u;
    if (drop && (seed >> 16) % drop == 0) return true;      /* lost, and reported as sent */
    (void)c; assert(!(v & 3u << 9));                 /* never drives a line high */
    int c0 = scl(s.reg), d0 = sda(s.reg); s.reg = v; int c1 = scl(v), d1 = sda(v);
    if (c0 && c1 && d0 && !d1) { if (s.mode != CMD && s.mode != DATA) s.crc = 0; s.mode = ADDR; s.bits = s.sh = s.pull = 0; }
    else if (c0 && c1 && !d0 && d1) { if (s.mode == DATA && s.idx >= 2 && s.bits == 1) { uint8_t k = 0; k = c8(c8(0, 0xc0), s.cmd); for (int i = 0; i < s.idx - 1; i++) k = c8(k, s.in[i]);
            if (k == s.in[s.idx - 1]) { s.commits++; memcpy(s.last, s.in, 8); if (!s.cmd) s.page = s.in[0]; } } s.mode = IDLE; }
    else if (!c0 && c1) { if (s.bits < 8 && s.mode != SEND) s.sh = s.sh << 1 | d1; if (s.mode == SEND && s.bits == 8 && d1) s.mode = OFF; s.bits++; }
    else if (c0 && !c1) {
        if (s.bits == 8 && s.mode >= ADDR && s.mode <= DATA) {
            int ok = 1; if (s.mode == ADDR) ok = !s.no_dev && (s.sh & 0xfe) == 0xc0; if (s.mode == DATA) s.in[s.idx++] = s.sh;
            if (ok) { s.crc = c8(s.crc, s.sh); if (s.mode == CMD) { s.cmd = s.sh; s.idx = 0; } } s.pull = ok; if (!ok) s.mode = OFF;
        } else if (s.bits == 9) { s.bits = 0; s.pull = 0;
            if (s.mode == ADDR) { if (s.sh & 1) { s.mode = SEND; load(); } else s.mode = CMD; } else if (s.mode == CMD) s.mode = DATA; else if (s.mode == SEND) s.idx++; s.sh = 0; }
        if (s.mode == SEND) bitout();
    }
    return true;
}
int main(void)
{
    struct port p = { get, put, 0, 0, 0 }; uint8_t b[8]; s.reg = 0x40600; 
    assert(pm_open(&p) == PM_OK);
    assert(pm_read(&p, 0xc0, 0x98, b, 1) == PM_OK && b[0] == 0x33);
    uint8_t one = 1; assert(pm_write(&p, 0xc0, 0, &one, 1) == PM_OK && s.commits == 1 && s.page == 1);
    assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_OK && (b[0] | b[1] << 8) == 1060);
    assert(pm_block(&p, 0xc0, 0xad, b, 4) == PM_OK && b[3] == 0x49 && b[2] == 0xd2);
    uint8_t zero = 0; assert(pm_write(&p, 0xc0, 0, &zero, 1) == PM_OK);
    b[0] = b[1] = 0x5a; assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_OK && !b[0] && !b[1]);   /* genuine zero */
    b[0] = 0x5a; s.sda_stuck = 1; assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_SDA_LOW && b[0] == 0x5a); s.sda_stuck = 0; put(0, 0x60000);
    s.scl_stuck = 1; assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_SCL_LOW && b[0] == 0x5a); s.scl_stuck = 0; put(0, 0x60000);
    s.mode = IDLE; s.no_dev = 1; assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_NACK_ADDRESS); s.no_dev = 0;
    s.flip = 1; assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_PEC && b[0] == 0x5a);
    s.flip = 0; s.commits = 0; drop = 20;                      /* 5 % of writes lost */
    for (int i = 0; i < 2000; i++) {
        const uint8_t n = i & 1;
        assert(pm_write(&p, 0xc0, 0, &n, 1) == PM_OK && s.commits == i + 1 && s.page == n);
        assert(pm_read(&p, 0xc0, 0x8b, b, 2) == PM_OK && (b[0] | b[1] << 8) == (n ? 1060 : 0));
    }
    assert(p.repeats > 1000);
    printf("PASS pmbus, %lu lost writes recovered\n", p.repeats);
}
