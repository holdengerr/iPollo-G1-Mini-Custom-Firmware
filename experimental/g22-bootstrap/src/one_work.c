#include "one_work.h"

static bool abort_work(struct work_session *session, enum work_stop reason)
{
    session->phase = WORK_STOPPED;
    session->stop = reason;
    session->result.pending = false;
    return false;
}

static bool active(const struct work_session *session)
{
    return session->phase >= WORK_INPUT && session->phase < WORK_DONE;
}

bool work_open(struct work_session *session, uint32_t epoch, bool qualified_boundary)
{
    if (session->phase != WORK_HELD || !qualified_boundary || epoch == 0)
        return false;
    session->epoch = epoch;
    session->phase = WORK_INPUT;
    return true;
}

bool work_feed(struct work_session *session, uint32_t epoch, const uint8_t *bytes, size_t size)
{
    if (!active(session))
        return false;
    if (epoch != session->epoch)
        return abort_work(session, STOP_GENERATION);
    if (session->phase != WORK_INPUT)
        return abort_work(session, STOP_REPLACEMENT);
    if (size == 0 || size > sizeof(session->input) - session->input_size)
        return abort_work(session, STOP_LENGTH);
    for (size_t i = 0; i < size; ++i)
        session->input[session->input_size + i] = bytes[i];
    session->input_size += size;
    if (session->input_size == sizeof(session->input))
        session->phase = WORK_COMPLETE_INPUT;
    return true;
}

static bool owned(const struct work_session *session, const struct work_control *control)
{
    return active(session) && control && control->owns_epoch &&
           control->owns_epoch(control->context, session->epoch);
}

struct guarded_bus {
    struct work_session *session;
    const struct work_control *control;
};

static bool read_word(void *context, uint32_t address, uint32_t *value)
{
    struct guarded_bus *guard = context;
    const struct g1_fixture *bus = &guard->control->bus;
    return owned(guard->session, guard->control) && bus->read_word(bus->context, address, value);
}

static bool write_word(void *context, uint32_t address, uint32_t value)
{
    struct guarded_bus *guard = context;
    const struct g1_fixture *bus = &guard->control->bus;
    return owned(guard->session, guard->control) && bus->write_word(bus->context, address, value);
}

static enum g1_boundary wait_turn(void *context, unsigned index)
{
    struct guarded_bus *guard = context;
    const struct g1_fixture *bus = &guard->control->bus;
    if (!owned(guard->session, guard->control))
        return G1_TICK_STALE;
    return bus->wait_ready_turn(bus->context, index);
}

bool work_run(struct work_session *session, const struct work_control *control, unsigned polls,
              uint8_t node, const uint8_t telemetry[4])
{
    if (session->phase != WORK_COMPLETE_INPUT)
        return false;
    if (!owned(session, control))
        return abort_work(session, STOP_GENERATION);
    if (!control->bus.read_word || !control->bus.write_word || !control->bus.wait_ready_turn)
        return abort_work(session, STOP_BACKEND);
    struct guarded_bus guard = {session, control};
    struct g1_fixture adapter = {&guard, read_word, write_word, wait_turn};
    session->phase = WORK_RUNNING;
    session->engine_status = g1_execute(session->input, &adapter, true, session->epoch, polls,
                                        node, telemetry, &session->result);
    if (session->phase != WORK_RUNNING) {
        session->result.pending = false;
        return false;
    }
    if (session->engine_status != G1_OK)
        return abort_work(session, STOP_BACKEND);
    if (!owned(session, control))
        return abort_work(session, STOP_GENERATION);
    session->phase = WORK_RESULT;
    return true;
}

bool work_publish(struct work_session *session, const struct work_control *control, uint32_t epoch)
{
    if (session->phase != WORK_RESULT)
        return false;
    if (epoch != session->epoch || !owned(session, control))
        return abort_work(session, STOP_GENERATION);
    session->phase = WORK_PUBLISHING;
    if (!control->publish_frame_once ||
        !control->publish_frame_once(control->context, session->result.frame, G1_RESULT_BYTES))
        return session->phase == WORK_PUBLISHING ? abort_work(session, STOP_PUBLISH) : false;
    if (session->phase != WORK_PUBLISHING)
        return false;
    if (!owned(session, control))
        return abort_work(session, STOP_GENERATION);
    session->phase = WORK_ACK;
    return true;
}

bool work_ack(struct work_session *session, const struct work_control *control, uint32_t epoch,
              const uint8_t *bytes, size_t size)
{
    if (session->phase != WORK_ACK)
        return false;
    if (epoch != session->epoch || !owned(session, control))
        return abort_work(session, STOP_GENERATION);
    if (size != 8 || bytes[0] != 0xff || bytes[1] != 0x55 || bytes[2] != 5 || bytes[3] != 0 ||
        bytes[4] != 0xa5 || bytes[5] != 0xa5 || bytes[6] != 0xbb || bytes[7] != 0x81 ||
        !g1_ack(&session->result, epoch, bytes))
        return abort_work(session, STOP_ACK);
    session->phase = WORK_DONE;
    return true;
}

void work_interrupt(struct work_session *session)
{
    if (active(session))
        abort_work(session, STOP_INTERRUPTED);
}

void work_expire(struct work_session *session)
{
    if (active(session))
        abort_work(session, STOP_TIMEOUT);
}
