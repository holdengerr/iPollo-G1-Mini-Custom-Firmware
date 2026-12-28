#ifndef G1_SEAM_RX_H
#define G1_SEAM_RX_H

#include "one_work.h"

enum seam_rx_status {
    SEAM_RX_OK, SEAM_RX_HELD, SEAM_RX_DIRTY, SEAM_RX_REVOKED,
    SEAM_RX_IO, SEAM_RX_INCOMPLETE, SEAM_RX_BAD_FRAME
};

struct seam_rx_port {
    void *context;
    bool (*owns_epoch)(void *, uint32_t);
    bool (*read_status)(void *, uint32_t *);
    bool (*read_byte)(void *, uint8_t *);
    bool (*advertise_armed)(void *, uint32_t);
};

/* An integration adapter, not a hardware implementation. Status bit 0 is RX
 * readable, as in the pinned transport. One serialized owner must supply the
 * callbacks. No callback is used until the caller qualifies the seam. */
enum seam_rx_status seam_receive_one(struct work_session *, const struct seam_rx_port *,
                                     uint32_t epoch, bool seam_qualified, unsigned status_budget);

#endif
