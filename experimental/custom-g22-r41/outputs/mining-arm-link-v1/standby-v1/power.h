#ifndef G1_POWER_H
#define G1_POWER_H
#include <stdbool.h>
#include <stdint.h>

/* Single writer. These are policy requests, never electrical commands. */
enum phase { UNKNOWN, STOPPING, RUNDOWN, STANDBY, SPINUP, INITIALIZING, CONNECTING, MINING, FAULT };
enum intent { STOP, START, RESTART, SETTINGS_CHANGED };
enum failure { NONE, CLOCK, STALE, PROTECTION, EXPIRED, LOAD, FAN, TRIP, POOL_FAILURE, RAIL_UNCONFIRMED };
struct power {
    uint64_t epoch, entered, last, deadline, transition, start_by, observed, valid_until;
    enum phase state;
    enum failure fault;
    bool restart;
};
struct sample {
    uint64_t epoch, transition, observed, valid_until;
    /* Values are conjunctive attestations from qualified local providers.
       All unknowns are false. Idle includes a measured sustained load bound. */
    bool protected_now, cooling_ok, owner_ok, fans_all, rail_health;
    bool work_closed, submissions_settled, execution_idle, rail_state_safe;
    bool rundown_complete, passive_qualified, standby_speed_qualified;
    bool initialized, pool_ready;
};
/* Validate each provider before taking the earlier expiry. */
static inline bool sample_window_valid(uint64_t observed,uint64_t until) {
    return observed<until && until-observed<=2000;
}
struct demand {
    bool allow_work, close_work, settle_submissions, stop_compute;
    bool maximum_fans, standby_curve, zero_rpm;
    bool initialize, connect_pool, emergency_trip;
};
void power_init(struct power *, uint64_t epoch, uint64_t now);
bool power_request(struct power *, uint64_t epoch, uint64_t transition,
                   enum intent, uint64_t now, uint64_t start_by);
struct demand power_tick(struct power *, const struct sample *, uint64_t now);
#endif
