#ifndef G1_NATIVE_CONTROLLER_H
#define G1_NATIVE_CONTROLLER_H
#include "receiver.h"
#include "observe.h"
#include "pool.h"

struct native_host {
    struct receiver serial;
    struct obs_reader monitor;
    struct admission host;
    struct gp_pool pool;
    struct pl_ledger *ledger;
    unsigned first_row;
    bool failed;
    uint64_t armed_ms, safety_ms, end_ms;
    uint32_t sample_budget_ms, max_jobs;
    bool armed, checked;
    uint8_t head, count, peak;
    uint32_t deferred, repeated;
    uint8_t pending[GL_QUEUE][GL_RESULT_SIZE];
    bool (*record)(void *,const struct obs_report *);
    void *ctx;
};

/* One serialized owner. None of the serial input callbacks perform durable
 * writes, proof validation, or socket operations. record must copy or reject. */
bool nh_open(struct native_host *, struct pl_ledger *, uint32_t session,
             uint64_t now, uint64_t gap, bool (*)(void *,const struct obs_report *), void *);
bool nh_arm(struct native_host *, uint32_t witness, uint64_t now, uint64_t end,
            uint32_t max_jobs, uint32_t sample_budget_ms);
bool nh_health(struct native_host *, uint64_t now, uint64_t request_ms,
               uint64_t reply_ms, uint64_t tach_ms, const uint32_t fan_rpm[4],
               uint32_t core_mv, bool control_ok);
bool nh_job(struct native_host *, const struct gp_job *, bool clean,
            uint64_t now, uint8_t wire[GL_JOB_SIZE]);
bool nh_read(struct native_host *, const uint8_t *bytes, size_t n, uint64_t now);
int nh_process(struct native_host *, uint64_t now, uint8_t ack[GL_META]);
bool nh_stage(struct native_host *,uint64_t);
bool nh_stage_next(struct native_host *,uint64_t);
#endif
