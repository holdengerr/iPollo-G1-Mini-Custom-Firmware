#include "seam_rx.h"

enum { PRIMARY_RX_READABLE = 1 };

static bool valid_node_zero_work(const uint8_t bytes[G1_WORK_BYTES])
{
    if (bytes[0] != 0xff || bytes[1] != 0x55 || bytes[2] != 0 || bytes[3] != 0)
        return false;
    uint16_t crc = 0;
    for (unsigned i = 2; i < G1_WORK_BYTES - 2; ++i) {
        crc ^= (uint16_t)bytes[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc == (((uint16_t)bytes[G1_WORK_BYTES - 2] << 8) | bytes[G1_WORK_BYTES - 1]);
}

static enum seam_rx_status stop(struct work_session *session, enum seam_rx_status reason)
{
    work_interrupt(session);
    return reason;
}

enum seam_rx_status seam_receive_one(struct work_session *session, const struct seam_rx_port *port,
                                     uint32_t epoch, bool seam_qualified, unsigned status_budget)
{
    if (!session || !port || !status_budget ||
        !seam_qualified || !epoch || !port->owns_epoch || !port->read_status ||
        !port->read_byte || !port->advertise_armed || session->phase != WORK_HELD ||
        session->input_size || session->result.pending)
        return SEAM_RX_HELD;
    void *context = port->context;
    if (!port->owns_epoch(context, epoch))
        return SEAM_RX_REVOKED;
    if (!work_open(session, epoch, true))
        return SEAM_RX_HELD;
    uint32_t status;
    if (!port->read_status(context, &status))
        return stop(session, SEAM_RX_IO);
    if (status & PRIMARY_RX_READABLE)
        return stop(session, SEAM_RX_DIRTY);
    if (!port->owns_epoch(context, epoch))
        return stop(session, SEAM_RX_REVOKED);
    if (!port->advertise_armed(context, epoch))
        return stop(session, SEAM_RX_IO);

    unsigned count = 0;
    for (unsigned turn = 0; turn < status_budget; ++turn) {
        if (!port->owns_epoch(context, epoch))
            return stop(session, SEAM_RX_REVOKED);
        if (!port->read_status(context, &status))
            return stop(session, SEAM_RX_IO);
        if (!(status & PRIMARY_RX_READABLE))
            continue;
        if (!port->owns_epoch(context, epoch))
            return stop(session, SEAM_RX_REVOKED);
        if (!port->read_byte(context, &session->input[count]))
            return stop(session, SEAM_RX_IO);
        if (++count == G1_WORK_BYTES) {
            if (!port->owns_epoch(context, epoch))
                return stop(session, SEAM_RX_REVOKED);
            if (!valid_node_zero_work(session->input))
                return stop(session, SEAM_RX_BAD_FRAME);
            if (!port->owns_epoch(context, epoch))
                return stop(session, SEAM_RX_REVOKED);
            /* The private buffer is quarantined until here. Frozen work_feed
             * copies into the same addresses at input_size==0, then commits. */
            return work_feed(session, epoch, session->input, count) ? SEAM_RX_OK :
                   stop(session, SEAM_RX_HELD);
        }
    }
    return stop(session, SEAM_RX_INCOMPLETE);
}
