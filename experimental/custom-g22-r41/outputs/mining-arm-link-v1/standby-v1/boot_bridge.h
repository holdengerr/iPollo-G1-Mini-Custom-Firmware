#ifndef G1_BOOT_BRIDGE_H
#define G1_BOOT_BRIDGE_H
#include "transfer.h"
#include "sense_host.h"
/* Must verify Linux boot, exclusive FD custody, MCU reset continuity,
 * supervision and absence of gaps. May only shorten the monotonic deadline. */
typedef bool (*continuity_fn)(void *,int,uint64_t,uint32_t,uint64_t *);
struct boot_bridge {
    struct loader_tx *tx;
    struct g1_sense receipt,sensor,command_trace;
    uint64_t confirmed;
    /* Preserve the two qualifying generations after later refreshes. */
    uint32_t prime_seq,ready_seq;
    uint64_t prime_begin_ns,ready_end_ns;
    uint64_t reset_epoch,ceiling;
    uint32_t session;
    int fd;
    continuity_fn check;
    void *ctx;
    bool failed,ready,claimed,active;
    uint64_t next_ns,trial_end;
};
bool bridge_confirm(struct boot_bridge *,const struct owner *,uint64_t completed,uint64_t by_ms);
bool bridge_begin(struct boot_bridge *,struct loader_tx *,int,uint64_t,uint64_t,continuity_fn,void *);
enum g1_sense_result bridge_step(struct boot_bridge *);
bool bridge_pending_current(struct boot_bridge *);
bool bridge_current(struct boot_bridge *,const struct owner *);
bool bridge_claim(struct boot_bridge *,const struct owner *,uint64_t end_ms);
bool bridge_guard(struct boot_bridge *,const struct owner *,bool uart_selected);
bool bridge_refresh(struct boot_bridge *,const struct owner *,bool sent,unsigned replies,bool final,unsigned *words);
#endif
