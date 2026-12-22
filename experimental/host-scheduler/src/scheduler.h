#ifndef G1_SCHEDULER_H
#define G1_SCHEDULER_H
#include "controller.h"
#include "pool_parser.h"

enum schedule_action {
    SC_ERROR=-1, SC_WAIT, SC_REQUEST_TEMPLATE, SC_ISSUE, SC_RECEIPT,
    SC_DUP_NOTIFICATION, SC_OLD_TEMPLATE, SC_OLD_CONNECTION, SC_QUEUED
};
struct scheduler {
    struct native_host *host;
    struct gp_job current;
    struct gp_receipt last;
    uint64_t connection, next_assignment, issued_ms, end_ms;
    uint32_t validity_ms, refresh_ms, stale;
    bool authenticated, template_pending, has_notification;
    bool waiting_job;
};
/* sc_line revokes as needed and replaces a single unsent assignment.
 * Its output parameter is unused for compatibility. Only the final
 * dispatcher may call sc_timer, with a fresh seed on a due refresh.
 * Each seed is allocated by the caller. Never persist a raw pool message. */
bool sc_init(struct scheduler *, struct native_host *, uint32_t validity_ms, uint32_t refresh_ms);
bool sc_begin(struct scheduler *, uint64_t fresh_connection);
void sc_end(struct scheduler *);
enum schedule_action sc_line(struct scheduler *, uint64_t source,
                             const char *, size_t, uint64_t now,
                             const uint8_t seed[8], uint8_t job[GL_JOB_SIZE]);
enum schedule_action sc_timer(struct scheduler *, uint64_t now, const uint8_t seed[8],
                              uint8_t job[GL_JOB_SIZE]);
#endif
