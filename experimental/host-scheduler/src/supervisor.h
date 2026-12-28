#ifndef G1_SYNTHETIC_SUPERVISOR_H
#define G1_SYNTHETIC_SUPERVISOR_H
#include "controller.h"

/* Offline evidence consumer. Every timestamp uses one target monotonic epoch.
 * boot and owner are non-reused references to verified boot and custody records.
 * bridge_seq counts all mailbox requests including unexpected ones. */
enum sv_flags {
    SV_OWNER=1, SV_LOCK=2, SV_PAGE1=4, SV_HIGH_PWM=8, SV_TACH=16,
    SV_SENSOR1=32, SV_WATCHDOG=64, SV_RECOVERY=128, SV_CONTROL=256,
    SV_GUARDS=511, SV_COLD=512, SV_UART_EMPTY=1024,
    SV_REAPED=2048, SV_QUIET=4096, SV_PHYSICAL_STOP=8192,
    SV_COOLED_THROUGH_STOP=16384, SV_ARCHIVED=32768
};
struct sv_frame {
    uint64_t boot,owner,now,tach,thermal,watchdog,bridge_seq;
    uint32_t flags,rpm[4],free_kib;
    uint16_t sensor1;
    bool hold,mailbox_idle;
};
enum sv_kind { SV_TICK,SV_REQUEST,SV_REPLY,SV_A4_TX,SV_RX,SV_WITNESS,SV_STOP };
struct sv_event {
    enum sv_kind kind;
    uint32_t word;          /* typed command, returned DATA0 or witness */
    uint32_t baseline;      /* DATA0 before clear */
    bool clear_verified;    /* DATA0 reread zero before command */
    const uint8_t *bytes;
    size_t n;
};
enum sv_phase { SV_EMPTY,SV_PAIR,SV_READY,SV_A4,SV_INIT,SV_POST,SV_ACTIVE,SV_HOLD,SV_RETIRED };
enum sv_fault { SV_NONE,SV_BAD_START,SV_IDENTITY,SV_CLOCK,SV_COOLING,SV_DEADLINE,
                SV_BRIDGE,SV_PROTOCOL,SV_NATIVE,SV_EXTERNAL };
struct sv {
    struct native_host *host;
    struct sv_frame last;
    enum sv_phase phase;
    enum sv_fault fault;
    uint64_t start,end,request,reply,first,second,arm,launch,stop_floor;
    uint32_t budget,max_jobs,baseline,progress;
    bool pending;
};
/* One fresh zeroed sv and nh_open host per attempt. No restart after a fault.
 * false on begin/step requires an independent stop while cooling continues.
 * allow is a one-operation permission, never cache it across time or I/O. */
bool sv_begin(struct sv *,struct native_host *,const struct sv_frame *,
              uint32_t budget_ms,uint64_t external_end_ms,uint32_t max_jobs);
bool sv_step(struct sv *,const struct sv_frame *,struct sv_event);
bool sv_allow(struct sv *,const struct sv_frame *);
bool sv_retire(struct sv *,const struct sv_frame *);
#endif
