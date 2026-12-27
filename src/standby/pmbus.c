#include "pmbus.h"

/* pin 1 = SDA, pin 2 = SCL: sample bit n, output latch 8+n, release 16+n */
enum { SDA_IN = 1u << 1, SCL_IN = 1u << 2, SDA_REL = 1u << 17, SCL_REL = 1u << 18, STRETCH = 40 };

const char *pm_name(enum pm_result r)
{
    static const char *const n[] = { "ok", "nack_address", "nack_command", "nack_data", "nack_read",
                                     "scl_low", "sda_low", "pec_mismatch", "link_error", "bad_length" };
    return (unsigned)r < sizeof n / sizeof *n ? n[r] : "?";
}
static uint8_t crc8(uint8_t c, uint8_t b)
{
    c ^= b;
    for (int i = 0; i < 8; i++) c = (uint8_t)(c & 0x80 ? c << 1 ^ 7 : c << 1);
    return c;
}
/* Open drain on both lines: the output latches stay low, the release bits do the switching. */
static bool drive(struct port *p, bool scl, bool sda)
{
    const uint32_t want = p->base | (scl ? SCL_REL : 0u) | (sda ? SDA_REL : 0u);
    uint32_t v;
    /* A write can be lost, or undone by the firmware's own read-modify-write of this register (it blinks pin 3),
     * and the bridge reports neither. Read the port back and repeat. If the undone level reached the bus as an
     * extra clock, the ACK or checksum fails and the caller repeats the whole transaction. */
    for (int i = 0; i < 8; i++) {
        if (i) p->repeats++;
        if (!p->put(p->context, want)) return false;
        if (p->get(p->context, &v) && (v & (SCL_REL | SDA_REL)) == (want & (SCL_REL | SDA_REL))) return true;
    }
    return false;
}
/* Raise SCL with SDA as given and sample SDA once SCL is seen high. */
static enum pm_result high(struct port *p, bool sda, bool *level)
{
    uint32_t v;
    if (!drive(p, true, sda)) return PM_LINK;
    for (int i = 0; i < STRETCH; i++) {
        if (!p->get(p->context, &v)) return PM_LINK;
        if (v & SCL_IN) { *level = (v & SDA_IN) != 0; return PM_OK; }
    }
    return PM_SCL_LOW;
}
static enum pm_result clock_bit(struct port *p, bool out, bool *in)
{
    if (!drive(p, false, out)) return PM_LINK;
    enum pm_result r = high(p, out, in);
    if (!drive(p, false, out)) return PM_LINK;
    return r;
}
#define TRY(x) do { enum pm_result r_ = (x); if (r_ != PM_OK) return r_; } while (0)
static enum pm_result start(struct port *p)
{
    bool sda;
    TRY(high(p, true, &sda));
    if (!sda) return PM_SDA_LOW;
    if (!drive(p, true, false) || !drive(p, false, false)) return PM_LINK;
    return PM_OK;
}
static enum pm_result stop(struct port *p)
{
    bool sda;
    if (!drive(p, false, false)) return PM_LINK;
    TRY(high(p, false, &sda));
    TRY(high(p, true, &sda));
    return sda ? PM_OK : PM_SDA_LOW;
}
static enum pm_result send(struct port *p, uint8_t b, enum pm_result nack, uint8_t *crc)
{
    bool in;
    for (int i = 7; i >= 0; i--) {
        const bool bit = b >> i & 1;
        TRY(clock_bit(p, bit, &in));
        if (in != bit) return PM_SDA_LOW;           /* another driver holds the line */
    }
    TRY(clock_bit(p, true, &in));
    *crc = crc8(*crc, b);
    return in ? nack : PM_OK;
}
static enum pm_result receive(struct port *p, bool last, uint8_t *b)
{
    bool in;
    unsigned v = 0;
    for (int i = 0; i < 8; i++) { TRY(clock_bit(p, true, &in)); v = v << 1 | in; }
    *b = (uint8_t)v;
    return clock_bit(p, last, &in);
}
enum pm_result pm_open(struct port *p)
{
    uint32_t v;
    bool sda;
    if (!p->get(p->context, &v)) return PM_LINK;
    p->base = v & ~(uint32_t)(SDA_IN | SCL_IN | 1u | 3u << 9 | 3u << 17);
    TRY(high(p, true, &sda));
    return sda ? PM_OK : PM_SDA_LOW;
}
static enum pm_result reading(struct port *p, uint8_t a, uint8_t c, uint8_t *t, unsigned n)
{
    uint8_t crc = 0;
    TRY(start(p));
    TRY(send(p, a, PM_NACK_ADDRESS, &crc));
    TRY(send(p, c, PM_NACK_COMMAND, &crc));
    TRY(start(p));
    TRY(send(p, a | 1, PM_NACK_READ, &crc));
    for (unsigned i = 0; i <= n; i++) {
        TRY(receive(p, i == n, &t[i]));
        if (i < n) crc = crc8(crc, t[i]);
    }
    return crc == t[n] ? PM_OK : PM_PEC;
}
enum pm_result pm_read(struct port *p, uint8_t a, uint8_t c, uint8_t *raw, unsigned n)
{
    uint8_t t[10];
    if (!n || n > 8) return PM_LENGTH;
    enum pm_result r = reading(p, a, c, t, n), e = stop(p);
    if (r == PM_OK) r = e;
    if (r == PM_OK) for (unsigned i = 0; i < n; i++) raw[i] = t[i];
    return r;
}
enum pm_result pm_block(struct port *p, uint8_t a, uint8_t c, uint8_t *raw, unsigned n)
{
    uint8_t t[9];
    if (!n || n > 7) return PM_LENGTH;
    enum pm_result r = pm_read(p, a, c, t, n + 1);
    if (r != PM_OK) return r;
    if (t[0] != n) return PM_LENGTH;
    for (unsigned i = 0; i < n; i++) raw[i] = t[i + 1];
    return PM_OK;
}
static enum pm_result writing(struct port *p, uint8_t a, uint8_t c, const uint8_t *d, unsigned n)
{
    uint8_t crc = 0;
    TRY(start(p));
    TRY(send(p, a, PM_NACK_ADDRESS, &crc));
    TRY(send(p, c, PM_NACK_COMMAND, &crc));
    for (unsigned i = 0; i < n; i++) TRY(send(p, d[i], PM_NACK_DATA, &crc));
    const uint8_t pec = crc;
    return send(p, pec, PM_NACK_DATA, &crc);
}
enum pm_result pm_write(struct port *p, uint8_t a, uint8_t c, const uint8_t *d, unsigned n)
{
    if (!n || n > 2) return PM_LENGTH;
    enum pm_result r = writing(p, a, c, d, n), e = stop(p);
    return r == PM_OK ? e : r;
}
