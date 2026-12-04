#include "engine.h"

enum {
    PROGRESS = 0x41000030u, READY = 0x41000084u, RUN = 0x41000000u,
    NONCE_HI = 0x4100008cu, NONCE_LO = 0x41000088u, PROOF = 0x41000100u
};

static uint16_t crc16(const uint8_t *first, unsigned length)
{
    uint16_t crc = 0;
    for (unsigned i = 0; i < length; ++i) {
        crc ^= (uint16_t)first[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u));
    }
    return crc;
}

static uint32_t be_word(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void put_word(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)(value >> 24);
    p[1] = (uint8_t)(value >> 16);
    p[2] = (uint8_t)(value >> 8);
    p[3] = (uint8_t)value;
}

static bool valid_frame(const uint8_t *p, unsigned length, uint8_t command)
{
    return p[0] == 0xff && p[1] == 0x55 && p[2] == command && p[3] <= 9 &&
           crc16(p + 2, length - 4) == ((uint16_t)p[length - 2] << 8 | p[length - 1]);
}

static bool stage(const uint8_t *work, const struct g1_fixture *bus)
{
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t address = i == 0 ? 0x41000090u : i == 1 ? 0x41000094u :
                           i == 2 ? 0x41000028u : 0x4100002cu;
        if (!bus->write_word(bus->context, address, be_word(work + 0xfe - 4 * i)))
            return false;
    }
    for (unsigned i = 0; i < 59; ++i) {
        if (!bus->write_word(bus->context, 0x410002e8u - 4 * i, be_word(work + 6 + 4 * i)))
            return false;
    }
    return bus->write_word(bus->context, 0x410002ecu, (uint32_t)work[4] << 8 | work[5]);
}

static enum g1_status collect(const struct g1_fixture *bus, uint8_t node,
                              const uint8_t telemetry[4], struct g1_result *result, uint32_t epoch)
{
    uint8_t *frame = result->frame;
    frame[0] = 0xff;
    frame[1] = 0x55;
    frame[2] = 4;
    frame[3] = node;
    for (unsigned i = 0; i < 44; ++i) {
        uint32_t address = i == 0 ? NONCE_HI : i == 1 ? NONCE_LO : PROOF + 4 * (i - 2);
        uint32_t value;
        if (!bus->read_word(bus->context, address, &value))
            return G1_IO;
        put_word(frame + 4 + 4 * i, value);
    }
    for (unsigned i = 0; i < 4; ++i)
        frame[180 + i] = telemetry[i];
    if (!bus->write_word(bus->context, READY, 0))
        return G1_IO;
    const uint16_t crc = crc16(frame + 2, 182);
    frame[184] = (uint8_t)(crc >> 8);
    frame[185] = (uint8_t)crc;
    result->epoch = epoch;
    result->pending = true;
    return G1_OK;
}

enum g1_status g1_execute(const uint8_t work[G1_WORK_BYTES], const struct g1_fixture *bus,
                          bool initialized_clean, uint32_t epoch, unsigned poll_limit,
                          uint8_t node, const uint8_t telemetry[4], struct g1_result *result)
{
    if (!initialized_clean || !bus || !bus->read_word || !bus->write_word || !bus->wait_ready_turn ||
        epoch == 0 || poll_limit == 0 || poll_limit > 32)
        return G1_HELD;
    if (result->pending)
        return G1_QUEUE;
    if (node > 9 || !valid_frame(work, G1_WORK_BYTES, 0))
        return G1_FRAME;
    uint32_t value;
    if (!stage(work, bus) || !bus->read_word(bus->context, PROGRESS, &value) ||
        !bus->write_word(bus->context, RUN, 1))
        return G1_IO;
    for (unsigned poll = 1; poll <= poll_limit; ++poll) {
        const enum g1_boundary boundary = bus->wait_ready_turn(bus->context, poll);
        switch (boundary) {
        case G1_TICK: break;
        case G1_TICK_REPLACED: return G1_REPLACED;
        case G1_TICK_STALE: return G1_STALE;
        case G1_TICK_RECOVERY: return G1_RECOVERY;
        default: return G1_IO;
        }
        if (!bus->read_word(bus->context, READY, &value))
            return G1_IO;
        if (value & 1u)
            return collect(bus, node, telemetry, result, epoch);
    }
    return G1_TIMEOUT;
}

bool g1_ack(struct g1_result *result, uint32_t epoch, const uint8_t ack[8])
{
    if (!result->pending || epoch != result->epoch || !valid_frame(ack, 8, 5) ||
        ack[4] != 0xa5)
        return false;
    result->pending = false;
    return true;
}
