/* Thermal-guarded serialized runtime after custom A4 initialization. */
#include "continuous_runtime.h"
#include "firmware.h"

#ifndef CONT_MAX_WORK
#define CONT_MAX_WORK 65535u
#endif

enum {
    PRIMARY_FIFO = 0x4f000480u, PRIMARY_STATUS = 0x4f000494u, RESULT_SLOT = 0x4f000208u,
    TX_READY = 0x40u, RX_READY = 1u, WIRE_POLL_COUNT = 0x4000000u, TX_POLL_COUNT = 0x800000u,
    ASIC_READY = 0x41000084u, ASIC_RUN = 0x41000000u,
    ASIC_PROGRESS = 0x41000030u, ASIC_NONCE_LO = 0x41000088u, ASIC_NONCE_HI = 0x4100008cu,
    WAIT_PER_READY_TURN = 0x400000u
};

__attribute__((section(".seam.session")))
struct work_session seam_session;

struct d_runtime_owner {
    bool active;
    uint32_t epoch;
    bool did_arm;
    bool first_asic_approved;
    bool did_run;
    bool saw_low_after_run;
    bool premature_ready;
    bool thermal_hold;
    bool thermal_trip;
    uint8_t telemetry[4];
};

#ifdef THERMAL_HOSTED
uint16_t thermal_stock_sensor0(void);
uint16_t thermal_stock_sensor1(void);
void thermal_gate_clocks(void);
uint8_t thermal_stock_hold(void);
#else
static uint16_t thermal_stock_sensor0(void)
{
    return g1_sample_sensor0_bcd();
}
static uint16_t thermal_stock_sensor1(void)
{
    return g1_sample_sensor1_bcd();
}
static void thermal_gate_clocks(void)
{
    g1_set_clock_control_words();
}
static uint8_t thermal_stock_hold(void)
{
    return *(volatile const uint8_t *)(uintptr_t)0x6de4u;
}
#endif

static bool valid_bcd(uint16_t value)
{
    for (unsigned shift = 0; shift < 16; shift += 4)
        if (((value >> shift) & 15u) > 9u)
            return false;
    return true;
}

static bool sample_protection(struct d_runtime_owner *state)
{
    uint16_t value = thermal_stock_sensor1();
    if (!valid_bcd(value)) {
        state->thermal_trip = true;
        thermal_gate_clocks();
        return false;
    }
    if (value >= 0x1951u) {
        state->thermal_hold = state->thermal_trip = true;
        thermal_gate_clocks();
        return false;
    }
    if (value < 0x1650u)
        state->thermal_hold = false;
    return !state->thermal_hold;
}

static bool send_bytes(void *context, const uint8_t *bytes, size_t size);

#ifdef D_RUNTIME_HOSTED
uint32_t d_runtime_read32(uint32_t address);
void d_runtime_write32(uint32_t address, uint32_t value);
#else
__attribute__((noipa))
static uint32_t d_runtime_read32(uint32_t address)
{
    return *(volatile const uint32_t *)(uintptr_t)address;
}

__attribute__((noipa))
static void d_runtime_write32(uint32_t address, uint32_t value)
{
    *(volatile uint32_t *)(uintptr_t)address = value;
}
#endif

static bool owns(void *context, uint32_t epoch)
{
    const struct d_runtime_owner *state = context;
    return state->active && epoch == state->epoch;
}

static bool uart_status(void *context, uint32_t *value)
{
    if (!owns(context, ((struct d_runtime_owner *)context)->epoch))
        return false;
    *value = d_runtime_read32(PRIMARY_STATUS);
    return true;
}

static bool uart_byte(void *context, uint8_t *value)
{
    if (!owns(context, ((struct d_runtime_owner *)context)->epoch))
        return false;
    *value = (uint8_t)d_runtime_read32(PRIMARY_FIFO);
    return true;
}

static bool d_runtime_arm(void *context, uint32_t epoch)
{
    struct d_runtime_owner *state = context;
    if (!owns(state, epoch) || state->did_arm || seam_session.phase != WORK_INPUT ||
        seam_session.epoch != epoch || seam_session.input_size || seam_session.result.pending)
        return false;
    state->did_arm = true;
    d_runtime_write32(RESULT_SLOT, CONT_ARM_BASE | (epoch & 0xffffu));
    return true;
}

__attribute__((noipa))
static bool d_runtime_first_touch(void *context, uint32_t epoch)
{
    struct d_runtime_owner *state = context;
    if (!owns(state, epoch) || !state->did_arm || state->first_asic_approved || state->did_run ||
        seam_session.epoch != epoch || seam_session.phase != WORK_COMPLETE_INPUT ||
        seam_session.input_size != G1_WORK_BYTES || seam_session.result.pending)
        return false;
    /* CRC and node are checked by seam_receive_one. One host owner must bind
     * the serial epoch to its actual Stratum work generation. */
    uint16_t display = thermal_stock_sensor0();
    if (!valid_bcd(display)) {
        state->thermal_trip = true;
        thermal_gate_clocks();
        return false;
    }
    state->telemetry[0] = (uint8_t)(display >> 8);
    state->telemetry[1] = (uint8_t)display;
    state->telemetry[2] = state->telemetry[3] = 0;
    if (!sample_protection(state))
        return false;
    uint8_t status[8] = {0xff, 0x55, 3, 0, state->telemetry[0], state->telemetry[1], 0, 0};
    uint16_t crc = 0;
    for (unsigned i = 2; i < 6; ++i) {
        crc ^= (uint16_t)status[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u));
    }
    status[6] = (uint8_t)(crc >> 8);
    status[7] = (uint8_t)crc;
    if (!send_bytes(context, status, sizeof(status)))
        return false;
    state->first_asic_approved = true;
    d_runtime_write32(RESULT_SLOT, UINT32_C(0x4dbb0000) | (epoch & 0xffffu));
    return true;
}

static bool permitted_read(uint32_t address)
{
    return address == ASIC_READY || address == ASIC_PROGRESS || address == ASIC_NONCE_LO ||
           address == ASIC_NONCE_HI || ((address & 3u) == 0 &&
           address >= 0x41000100u && address <= 0x410001a4u);
}

static bool permitted_write(uint32_t address, uint32_t value)
{
    if (address == ASIC_RUN)
        return value == 1;
    if (address == ASIC_READY)
        return value == 0;
    return address == 0x41000028u || address == 0x4100002cu ||
           address == 0x41000090u || address == 0x41000094u ||
           ((address & 3u) == 0 && address >= 0x41000200u && address <= 0x410002ecu);
}

static bool d_runtime_asic_read(void *context, uint32_t address, uint32_t *value)
{
    struct d_runtime_owner *state = context;
    if (!owns(context, state->epoch) || !state->first_asic_approved || !permitted_read(address))
        return false;
    *value = d_runtime_read32(address);
    if (address == ASIC_READY && !state->did_run)
        d_runtime_write32(RESULT_SLOT, UINT32_C(0x4dbc0000) | (state->epoch & 0xffffu));
    if (address == ASIC_READY && state->did_run && !state->saw_low_after_run) {
        if (*value & 1u) {
            state->premature_ready = true;
            return false;
        }
        state->saw_low_after_run = true;
    }
    return true;
}

static bool d_runtime_asic_write(void *context, uint32_t address, uint32_t value)
{
    struct d_runtime_owner *state = context;
    if (!owns(context, state->epoch) || !state->first_asic_approved || !permitted_write(address, value) ||
        (address == ASIC_RUN && state->did_run))
        return false;
    d_runtime_write32(address, value);
    if (address == ASIC_RUN) {
        state->did_run = true;
        d_runtime_write32(RESULT_SLOT, CONT_RUN_BASE | (state->epoch & 0xffffu));
    }
    return true;
}

__attribute__((noipa))
static enum g1_boundary d_runtime_wait_turn(void *context, unsigned poll)
{
    struct d_runtime_owner *state = context;
    if (!owns(context, state->epoch) || !state->first_asic_approved || !state->did_run ||
        poll == 0 || poll > 32)
        return G1_TICK_STALE;
    if ((poll & 3u) == 0 && !sample_protection(state))
        return G1_TICK_RECOVERY;
#ifndef D_RUNTIME_HOSTED
    /* First ready sample is immediate. Later samples get a fixed bound on
     * returning instructions, with no physical elapsed-time claim. */
    unsigned remaining = poll == 1 ? 0 : WAIT_PER_READY_TURN;
    if (remaining)
        __asm__ volatile("1: addi %0, %0, -1\n bnez %0, 1b" : "+r"(remaining) : : "memory");
#endif
    return G1_TICK;
}

static bool send_bytes(void *context, const uint8_t *frame, size_t size)
{
    unsigned budget = TX_POLL_COUNT;
    for (size_t offset = 0; offset < size;) {
        uint32_t status;
        do {
            if (!budget-- || !uart_status(context, &status))
                return false;
        } while (!(status & TX_READY));
        size_t batch = size - offset < 64 ? size - offset : 64;
        for (size_t index = 0; index < batch; ++index) {
            if (!owns(context, ((struct d_runtime_owner *)context)->epoch))
                return false;
            d_runtime_write32(PRIMARY_FIFO, frame[offset++]);
        }
    }
    return true;
}

static bool d_runtime_publish_once(void *context, const uint8_t *frame, size_t size)
{
    return size == G1_RESULT_BYTES && send_bytes(context, frame, size);
}

static bool d_runtime_receive_ack(void *context, uint32_t epoch, uint8_t out[8])
{
    unsigned budget = WIRE_POLL_COUNT;
    for (unsigned i = 0; i < 8;) {
        uint32_t status;
        if (!budget-- || !owns(context, epoch) || !uart_status(context, &status))
            return false;
        if (status & RX_READY) {
            if (!uart_byte(context, &out[i]))
                return false;
            ++i;
        }
    }
    return true;
}

void seam_layout_entry_c(void)
{
    if (d_runtime_endpoint() != CONT_ENDPOINT) {
        d_runtime_write32(RESULT_SLOT, CONT_FETCH_REJECT);
        return;
    }
    struct d_runtime_owner owner;
    owner.active = true;
    struct full_work_platform p;
    p.rx.context = &owner;
    p.rx.owns_epoch = owns;
    p.rx.read_status = uart_status;
    p.rx.read_byte = uart_byte;
    p.rx.advertise_armed = d_runtime_arm;
    p.execution.context = &owner;
    p.execution.bus.context = &owner;
    p.execution.bus.read_word = d_runtime_asic_read;
    p.execution.bus.write_word = d_runtime_asic_write;
    p.execution.bus.wait_ready_turn = d_runtime_wait_turn;
    p.execution.owns_epoch = owns;
    p.execution.publish_frame_once = d_runtime_publish_once;
    p.permit_first_asic_touch = d_runtime_first_touch;
    p.receive_ack = d_runtime_receive_ack;
    p.context = &owner;
    owner.thermal_hold = thermal_stock_hold() != 0;
    owner.thermal_trip = false;
    for (uint32_t epoch = 1; epoch <= CONT_MAX_WORK && owner.active; ++epoch) {
        /* Each session reuses the same private RAM only after an exact ACK.
         * A failed or ambiguous transaction parks the MCU for host recovery. */
        uint32_t *words = (uint32_t *)&seam_session;
        for (unsigned i = 0; i < sizeof(seam_session) / sizeof(uint32_t); ++i)
            words[i] = 0;
        owner.epoch = epoch;
        owner.did_arm = false;
        owner.first_asic_approved = false;
        owner.did_run = false;
        owner.saw_low_after_run = false;
        owner.premature_ready = false;
        owner.thermal_trip = false;
        enum full_work_status result = full_work_once(&seam_session, &p, epoch, true,
                                                     WIRE_POLL_COUNT, 32, owner.telemetry);
        if (!owns(&owner, epoch))
            break;
        if (result != FULL_WORK_OK || owner.premature_ready) {
            d_runtime_write32(RESULT_SLOT, CONT_FAIL_BASE |
                              ((epoch & 0xffu) << 8) |
                              (owner.thermal_trip ? 0x40u :
                               owner.premature_ready ? 0x80u : (unsigned)result));
            break;
        }
        d_runtime_write32(RESULT_SLOT, CONT_DONE_BASE | (epoch & 0xffffu));
    }
    owner.active = false;
}
