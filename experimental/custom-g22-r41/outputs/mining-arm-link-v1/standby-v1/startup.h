#ifndef G1_STARTUP_H
#define G1_STARTUP_H
#include "owner.h"
#include "rail_service.h"
#include "uart_linux.h"

/* One nonmovable instance per initialization. Caller has already verified
 * cold custody and initialized the thermal gate. Latest publication is the
 * monotonic receipt time of a new tach epoch, never a poll timestamp. */
struct startup {
    struct owner *owner;
    struct boot_bridge *bridge;
    struct nr *reactor;
    struct gu_uart *uart;
    struct rail_actor *rail;
    bool (*tach)(void *,uint64_t *epoch,uint64_t *publication);
    bool (*witness)(void *,uint32_t *);
    uint64_t epoch,transition,publication,tach_epoch,sent,prepared_at,next_witness;
    unsigned pair;
    bool failed,ready;
    /* Diagnostic only, target monotonic ms. Zero means not observed. */
    uint64_t tx_floor_ms,arm_ms,first_report_ms,selected_report_ms;
    uint32_t deferred_turns;
};
/* Fill pointers, callbacks, epoch and transition once. Other fields zero.
 * Call after owner_tick and Stop service. -1 requires immediate external
 * trip, 0 pending, 1 post-ARM qualification complete. No retry. */
int startup_turn(struct startup *);
/* Called under the CONNECTING permit before collecting the socket. */
bool startup_wait(struct startup *);
#endif
