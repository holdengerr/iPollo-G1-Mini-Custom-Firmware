#ifndef G1_REACTOR_H
#define G1_REACTOR_H

#include "thermal.h"

enum nr_fault { NR_OK, NR_CONFIG, NR_GUARD, NR_DEADLINE, NR_PROTOCOL,
                NR_IO, NR_DRAIN, NR_ENTROPY, NR_UNCERTAIN };
struct nr_receipt {
    uint32_t session;
    uint64_t frame, observed_ms;
};
struct nr_ops {
    void *ctx;
    /* Negative is failure, zero is pending, positive supplies a new
     * frame-specific receipt of physical TX empty. Never infer from POLLOUT. */
    int (*empty)(void *,struct nr_receipt *);
    bool (*seed)(void *,uint8_t seed[8]);
    uint32_t write_ms, line_ms, login_ms, reply_ms, ack_ms, rail_ms;
};
struct nr_stats {
    uint64_t turns,serial_rx,pool_rx,lines,jobs,acks,submits,suppressed;
    uint64_t serial_pressure,pool_pressure,reconnects,discarded_partial;
    uint64_t query_attempts,query_missed,query_skipped,query_pressure;
    uint64_t query_writes,query_drained;
    uint64_t renew_deferred,renew_checks,renew_sent,renew_lapsed;
    uint64_t last_write_ms,drained_ms;
};
struct nr {
    /* Initialize this embedded gate before nr_attach, never copy or move. */
    struct tg gate;
    struct nr_ops ops;
    struct nr_stats stats;
    int uart_in, uart_out, pool;
    uint64_t control_by,line_by,serial_by,pool_by,drain_by,frame;
    uint64_t renew_by;
    uint32_t renew_packet;
    bool rail_next; /* optional successor, requires rail_stage */
    uint64_t rail_next_at;
    bool rail_stage; /* opt in before first nr_once */
    uint64_t rail_previewed;
    bool renew_observer; /* opt-in, set before the first query */
    uint64_t query_at,query_frame; /* zero query_at disables opportunities */
    size_t used;
    char line[GPP_MAX_LINE+1];
    bool template_due;
    enum nr_fault fault;
};
/* All descriptors are borrowed, nonblocking and close-on-exec. Caller has
 * sent exactly one login request on an authenticated transport. No replies
 * consumed yet. Use a single exclusive owner and suppress SIGPIPE externally. */
bool nr_attach(struct nr *,struct scheduler *,int uart_in,int uart_out,int pool,
               const struct nr_ops *);
bool nr_reconnect(struct nr *,int new_pool,uint64_t fresh_connection);
/* One bounded service turn. Call during silence as well. A false result
 * requires independent stop and recovery. No control of devices here. */
bool nr_once(struct nr *,unsigned maximum_wait_ms);

#endif
