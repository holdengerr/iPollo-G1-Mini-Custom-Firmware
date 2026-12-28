#ifndef G1_ACTIVATION_H
#define G1_ACTIVATION_H
#include "foreground.h"
#include "boot_bridge.h"
#include "rail_provider.h"

/* One stable slot per owner. UART and reactor are borrowed. Never clear a
 * live device handle. Independent stop and UART teardown precede recycle. */
typedef int (*activation_send)(void *,int,uint64_t,const unsigned char [8]);
struct activation {
    struct foreground worker;
    struct startup init;
    struct rail_actor rail;
    struct rail_provider provider;
    struct g1_issue initial,observed;
    uint64_t image_words,receipt_transfers;
    uint64_t first_write_ms,last_write_ms; /* owner clock, never UART time */
    bool reconciled,staged;
    struct g1_issue stage_history;
    struct loader_tx tx;
    struct boot_bridge boot;
    struct session_image image;
    int bus;
    uint64_t generation,limit_ns;
    continuity_fn continuity;
    activation_send send;
    void *ctx;
    struct demand permit;
    uint64_t permit_transition,permit_observed;
    bool failed,write_attempted,retired;
};
/* Prepopulate init (owner, reactor, freshly acquired uart, tach, witness)
 * and rail providers. The continuity provider must also verify custody,
 * reset state throughout, and RX quiet only during transfer. A false result ends this dispatch. */
bool activation_prepare(struct activation *,struct pl_ledger *,const struct session_image *,
                        int bus,uint64_t generation,uint64_t limit_ns,continuity_fn,activation_send,void *);
enum tx_phase activation_word(struct activation *);
/* Revalidate the current stage before yielding to control traffic. */
bool activation_wait_current(struct activation *);
/* Provider verifies independent release and fresh ready for this transfer. */
bool activation_receipt(struct activation *,bool (*released)(void *,const struct loader_tx *));
struct control;
enum activation_result { ACT_TRIP=-1, ACT_PROGRESS, ACT_READY, ACT_STOPPED, ACT_WAIT };
/* Pump once after servicing independent protection. supply a new sample only
 * when available. A null sample never extends the current permission.
 * ACT_TRIP and ACT_STOPPED require immediate external stop and retained cooling. */
enum activation_result activation_turn(struct activation *,struct control *,const struct sample *,
                                        bool (*released)(void *,const struct loader_tx *));
/* After foreground_begin. Service independent protection before every call.
 * Only fresh samples can advance owner state or extend the active lease.
 * ACT_WAIT on a phase transition requires a new observation before work. */
enum activation_result activation_active(struct activation *,struct control *,
                                          const struct sample *,uint64_t restart_budget_ms);
/* Initial stop, rundown, standby and spinup. Null observations permit control
 * and collection only. No output authorization survives a state change. */
struct demand owner_idle_turn(struct owner *,struct control *,const struct sample *,uint64_t start_budget_ms);
bool activation_recycle(struct activation *,struct owner *);
#endif
