#ifndef G1_ENGINE_H
#define G1_ENGINE_H
#include "mining_link.h"
#include "reactor.h"

/* The board binding owns immutable review pins and actual physical leases.
 * Only a compiled-in binding may enable run. No environment, command line,
 * network message or dashboard setting can provide protection attestations. */
struct engine {
    struct linked_parent parent;
    struct mining_link mining;
    struct device device;
    struct owner owner;
    struct control control;
    struct activation slot;
    struct native_host host;
    struct gu_uart uart;
    struct nr reactor;
    struct bytes approved[PARTS];
    struct stop_channel stop;
    const char *stage,*proposals,*approval,*ledger_path;
    void *context;
    void (*revoke)(void *);
    /* Supply a new observation, no update, or failure. Never block. */
    int (*sample)(void *,const struct owner *,struct sample *);
    /* Independently maintain protection through pre-admission and reap.
     * Return the actual currently enforced monotonic lease expiry. */
    uint64_t (*protect)(struct linked_parent *);
    /* Post-handoff providers are observation-only. No UART, G22 or bus
     * access, including through protection.observe and trip callbacks. */
    uint64_t (*passive_lease)(struct linked_parent *);
    bool (*passive_worker)(struct engine *);
    uint64_t end_ns;
};
struct board_binding {
    int (*check)(struct engine *);
    bool (*prepare)(struct engine *);
    void (*abort)(struct engine *);
};
extern const struct board_binding g1_board;
bool board_startup_tach(uint64_t now_ns);
bool board_trace_close(const struct engine *);
#endif
