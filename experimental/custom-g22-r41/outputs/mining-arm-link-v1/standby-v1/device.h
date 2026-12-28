#ifndef G1_DEVICE_H
#define G1_DEVICE_H
#include "activation.h"
#include "control.h"
#include "rail_provider.h"

/* Stable borrowed objects for one owner. Set session-specific fields before
 * admission and retain them through teardown. No default hardware providers. */
/* Acquisition can wait for three replies (10 ms deadline each).
 * Release awaits one further parent reply under its own 10 ms deadline. Acquisition checks exclusive custody,
 * without initiating a transfer. Recovery attests that a partial image is
 * independently contained. Release closes both handles exactly once. */
struct device_io {
    void *ctx;
    int (*grant)(void *,uint64_t,uint32_t);
    bool (*acquire)(void *,struct gu_uart *,int *,uint64_t,uint32_t);
    bool (*recovered)(void *,const struct loader_tx *,const struct stop_ticket *,uint64_t *);
    bool (*release)(void *,struct gu_uart *,int *);
    bool (*current)(void *,int);
};
struct slot_receipt {
    uint64_t begin_ns,pointer_ns,end_ns;
    int pointer_rc,pointer_errno,read_rc,read_errno;
    uint32_t marker;
};
struct device {
    const struct pulse_writer *pulse;
    struct owner *owner;
    struct activation *slot;
    struct control *control;
    struct pl_ledger *ledger;
    struct native_host *host;
    uint64_t start_budget_ms;
    struct session_image image;
    struct device_io io;
    /* Optional selected-bus path. Supply both or neither. The incoming
     * history is immutable and must name a different previous writer.
     * A cold start requires an explicit one-shot board grant. Only
     * retirement in this worker may supply same-process history. */
    const struct g1_issue *rail_history;
    rail_lease rail_guard;
    bool (*command_grant)(void *,uint64_t,uint32_t,int,uint64_t *);
    struct slot_receipt cold_command;
    bool cold_attempted;
    struct g1_issue retained;
    bool rail_interrupted;
    /* Internal custody snapshot. Never change it while the owner holds this device. */
    struct device_io held_io;
    struct gu_uart *held_uart;
    int held_fd;
    int bus;
    uint64_t generation,receipt_end_ns,trial_end_ms;
    continuity_fn continuity;
    activation_send send;
    bool (*released)(void *,const struct loader_tx *);
    void *bus_ctx;
    tg_source source;
    void *source_ctx;
    bool (*record)(void *,const struct obs_report *);
    void *record_ctx;
};
/* One dispatch after independent protection service. Never
 * interpret progress as evidence of physical readiness. ACT_READY marks
 * verified receipt only. Call again to enter the foreground. */
bool device_handoff(struct device *);
enum activation_result device_step(struct device *,const struct sample *,struct demand *);
#endif
