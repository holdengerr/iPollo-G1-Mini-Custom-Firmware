#include "async_core.h"

static uint16_t crc16(const uint8_t *data, unsigned count)
{
    uint16_t crc = 0;
    for (unsigned i = 0; i < count; ++i) {
        crc ^= (uint16_t)data[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000u) ? 0x1021u : 0u));
    }
    return crc;
}

static bool valid_work(const uint8_t *work)
{
    return work[0] == 0xff && work[1] == 0x55 && work[2] == 0 && work[3] == 0 &&
        crc16(work + 2, ASYNC_WORK_BYTES - 4) ==
        ((uint16_t)work[ASYNC_WORK_BYTES - 2] << 8 | work[ASYNC_WORK_BYTES - 1]);
}

static void copy_bytes(uint8_t *to, const uint8_t *from, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        to[i] = from[i];
}

static bool identical(const uint8_t *first, const uint8_t *second, unsigned count)
{
    for (unsigned i = 0; i < count; ++i)
        if (first[i] != second[i]) return false;
    return true;
}

static bool fail(struct async_core *core)
{
    core->phase = ASYNC_FAULT;
    if (core->ops.event)
        core->ops.event(core->ops.context, core->generation, ASYNC_EVENT_FAULT);
    return false;
}

static bool capture_ready_result(struct async_core *core);

void async_init(struct async_core *core, const struct async_ops *ops)
{
    core->phase = ASYNC_IDLE;
    core->generation = core->previous_generation = 0;
    core->has_previous = core->replacement_unfenced = false;
    core->ops.context = ops->context;
    core->ops.stage_run = ops->stage_run;
    core->ops.work_accept_reply = ops->work_accept_reply;
    core->ops.ready = ops->ready;
    core->ops.ready_snapshot = ops->ready_snapshot;
    core->ops.collect = ops->collect;
    core->ops.send = ops->send;
    core->ops.thermal_ok = ops->thermal_ok;
    core->ops.event = ops->event;
    if (core->ops.event)
        core->ops.event(core->ops.context, 1, ASYNC_EVENT_ARM);
}

bool async_accept_work(struct async_core *core, uint32_t generation,
                       const uint8_t work[ASYNC_WORK_BYTES])
{
    if (core->phase == ASYNC_FAULT || core->phase == ASYNC_ACK_PENDING ||
        !generation || generation != core->generation + 1 || !valid_work(work))
        return false;
    if (!core->ops.stage_run || !core->ops.work_accept_reply || !core->ops.ready ||
        !core->ops.ready_snapshot || !core->ops.collect ||
        !core->ops.send || !core->ops.thermal_ok)
        return fail(core);
    if (!core->ops.thermal_ok(core->ops.context))
        return fail(core);
    /* The complete-frame snapshot precedes CRC validation and this thermal
     * check. Recheck immediately before replacing the old generation in
     * software, while its current work and result attribution are intact. */
    if (core->phase == ASYNC_RUNNING &&
        core->ops.ready_snapshot(core->ops.context)) {
        (void)capture_ready_result(core);
        return false; /* Host ACKs old CMD04, observes ARM, then replays work. */
    }
    if (core->generation != 0) {
        if (identical(work, core->current, ASYNC_WORK_BYTES))
            return false; /* Exact replay has no independent origin. */
        copy_bytes(core->previous, core->current, ASYNC_WORK_BYTES);
        core->previous_generation = core->generation;
        core->has_previous = core->replacement_unfenced = true;
    }
    copy_bytes(core->current, work, ASYNC_WORK_BYTES);
    core->generation = generation;
    if (core->ops.event)
        core->ops.event(core->ops.context, generation, ASYNC_EVENT_RECEIVED);
    if (!core->ops.stage_run(core->ops.context, core->current))
        return fail(core);
    core->phase = ASYNC_RUNNING;
    if (!core->ops.work_accept_reply(core->ops.context, generation))
        return fail(core);
    if (core->ops.event)
        core->ops.event(core->ops.context, generation, ASYNC_EVENT_RUN);
    return true;
}

static bool capture_ready_result(struct async_core *core)
{
    uint8_t frame[ASYNC_RESULT_BYTES];
    if (!core->ops.collect(core->ops.context, frame) ||
        !core->ops.send(core->ops.context, frame))
        return fail(core);
    core->phase = ASYNC_ACK_PENDING;
    if (core->ops.event)
        core->ops.event(core->ops.context, core->generation, ASYNC_EVENT_RESULT);
    return true;
}

bool async_capture_ready_once(struct async_core *core)
{
    if (core->phase != ASYNC_RUNNING) return false;
    if (!core->ops.thermal_ok(core->ops.context)) return fail(core);
    return capture_ready_result(core);
}

bool async_poll_once(struct async_core *core)
{
    if (core->phase != ASYNC_RUNNING)
        return false;
    if (!core->ops.thermal_ok(core->ops.context))
        return fail(core);
    bool ready = false;
    if (!core->ops.ready(core->ops.context, &ready))
        return fail(core);
    if (!ready)
        return true; /* No proof is ordinary; stay receptive to new work. */
    return capture_ready_result(core);
}

bool async_accept_ack(struct async_core *core, const uint8_t ack[ASYNC_ACK_BYTES])
{
    if (core->phase != ASYNC_ACK_PENDING || ack[0] != 0xff || ack[1] != 0x55 ||
        ack[2] != 5 || ack[3] != 0 || ack[4] != 0xa5 || ack[5] != 0xa5 ||
        ack[6] != 0xbb || ack[7] != 0x81)
        return false;
    core->phase = ASYNC_IDLE;
    if (core->ops.event) {
        core->ops.event(core->ops.context, core->generation, ASYNC_EVENT_DONE);
        core->ops.event(core->ops.context, core->generation + 1, ASYNC_EVENT_ARM);
    }
    return true;
}

enum async_result_class async_classify_result(bool validates_current,
                                              bool validates_previous)
{
    if (validates_current && !validates_previous) return ASYNC_NEW_ONLY;
    if (validates_previous && !validates_current) return ASYNC_OLD_ONLY;
    return ASYNC_AMBIGUOUS;
}
