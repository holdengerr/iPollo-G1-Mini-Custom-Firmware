#ifndef G1_FULL_WORK_DISPATCH_H
#define G1_FULL_WORK_DISPATCH_H

#include "seam_rx.h"

enum full_work_status {
    FULL_WORK_OK, FULL_WORK_HELD, FULL_WORK_INTAKE_FAILED, FULL_WORK_REVOKED,
    FULL_WORK_UNCLEAN, FULL_WORK_RUN_FAILED, FULL_WORK_PUBLISH_FAILED, FULL_WORK_ACK_FAILED
};

struct full_work_platform {
    struct seam_rx_port rx;
    struct work_control execution;
    bool (*permit_first_asic_touch)(void *, uint32_t);
    bool (*receive_ack)(void *, uint32_t, uint8_t[8]);
    void *context;
};

/* One serialized owner. The permit is supplied independently of both A4
 * guard success and the input bytes. A low READY sample cannot replace it. */
enum full_work_status full_work_once(struct work_session *, const struct full_work_platform *,
                                     uint32_t epoch, bool seam_qualified,
                                     unsigned rx_budget, unsigned ready_polls,
                                     const uint8_t telemetry[4]);

#endif
