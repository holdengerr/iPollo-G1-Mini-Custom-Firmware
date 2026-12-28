#ifndef G1_CAMPAIGN_POOL_H
#define G1_CAMPAIGN_POOL_H
#include "proof_ledger.h"

/* Serialized owner. Inputs are decoded and range checked by the caller.
 * No parser, credentials, socket or automatic retries. */
enum { GP_PENDING = 16, GP_LINE = 704 };
struct gp_job {
    uint64_t pool, assignment, job_id, difficulty;
    uint32_t height, deadline_ms;
    uint8_t header[238], seed[8];
};
struct gp_receipt {
    uint64_t pool, assignment, job_id, difficulty;
    uint32_t epoch, session, job, proof, height, request, sent_ms;
    uint32_t ledger_row;
};
struct gp_pool {
    struct admission *host;
    const struct pl_ledger *ledger;
    uint64_t pool, last_pool, job_ids[AD_JOBS], accepted_work;
    uint32_t generations[AD_JOBS], next_id, cursor, accepted, rejected, unknown;
    /* Set only by the serialized owner before any send attempt. */
    uint32_t wait_request, unwritten_request;
    struct gp_receipt pending[GP_PENDING];
    /* Copy at admission. A job ring slot may be reused before its reply. */
    struct {
        unsigned row;
        uint8_t header[238];
    } origin[GP_PENDING];
    struct gp_witness {
        struct gp_receipt receipt;
        unsigned row;
        uint8_t header[238];
    } distinct[2];
};
enum gp_action { GP_ERROR = -1, GP_IDLE, GP_SUPPRESSED, GP_SENT, GP_FULL, GP_UNKNOWN, GP_DEFER };
enum gp_result { GP_ACCEPT = 1, GP_REJECT, GP_UNCERTAIN };
typedef uint32_t (*gp_clock)(void *);
/* An input race before the first send can set wait_request to the
 * exact pending ID and return false. Discard all serialized bytes. Any
 * attempted write excludes this path, even if it reports zero bytes.
 * Return true only after accepting this complete newline-terminated line.
 * A partial or uncertain write invalidates the connection. Never defer it. */
typedef bool (*gp_write)(void *, const struct gp_receipt *, const char *, size_t);

bool gp_init(struct gp_pool *, struct admission *, const struct pl_ledger *);
bool gp_connect(struct gp_pool *, uint64_t fresh_pool);
void gp_disconnect(struct gp_pool *);
bool gp_clean(struct gp_pool *); /* revoke immediately even before replacement */
bool gp_issue(struct gp_pool *, const struct gp_job *, uint32_t now_ms,
              bool clean, uint8_t wire[GL_JOB_SIZE]);
enum gp_action gp_send_next(struct gp_pool *, gp_clock, gp_write, void *);
/* Exact decoded string ID. Only a validated, unambiguous success is GP_ACCEPT. */
bool gp_reply(struct gp_pool *, uint64_t pool, const char *id, size_t length,
              enum gp_result, struct gp_receipt *out);
#endif
