#include "full_work_dispatch.h"

enum { ASIC_READY = 0x41000084u };

static enum full_work_status fail(struct work_session *session, enum full_work_status reason)
{
    work_interrupt(session);
    return reason;
}

enum full_work_status full_work_once(struct work_session *session,
                                     const struct full_work_platform *platform,
                                     uint32_t epoch, bool seam_qualified,
                                     unsigned rx_budget, unsigned ready_polls,
                                     const uint8_t telemetry[4])
{
    if (!session || !platform || !telemetry || !ready_polls || ready_polls > 32)
        return FULL_WORK_HELD;
    const struct work_control *execution = &platform->execution;
    const struct g1_fixture *bus = &execution->bus;
    if (!execution->owns_epoch || !bus->read_word || !bus->write_word || !bus->wait_ready_turn ||
        !execution->publish_frame_once || !platform->permit_first_asic_touch || !platform->receive_ack)
        return FULL_WORK_HELD;
    if (seam_receive_one(session, &platform->rx, epoch, seam_qualified, rx_budget) != SEAM_RX_OK)
        return FULL_WORK_INTAKE_FAILED;
    if (!execution->owns_epoch(execution->context, epoch))
        return fail(session, FULL_WORK_REVOKED);
    if (!platform->permit_first_asic_touch(platform->context, epoch))
        return fail(session, FULL_WORK_HELD);
    if (!execution->owns_epoch(execution->context, epoch))
        return fail(session, FULL_WORK_REVOKED);

    uint32_t ready;
    if (!bus->read_word(bus->context, ASIC_READY, &ready) || ready & 1u)
        return fail(session, FULL_WORK_UNCLEAN);
    if (!work_run(session, execution, ready_polls, 0, telemetry))
        return FULL_WORK_RUN_FAILED;
    if (!work_publish(session, execution, epoch))
        return FULL_WORK_PUBLISH_FAILED;
    uint8_t ack[8];
    if (!execution->owns_epoch(execution->context, epoch) ||
        !platform->receive_ack(platform->context, epoch, ack) ||
        !work_ack(session, execution, epoch, ack, sizeof(ack)))
        return fail(session, FULL_WORK_ACK_FAILED);
    return FULL_WORK_OK;
}
