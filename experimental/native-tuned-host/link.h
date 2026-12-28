#ifndef G1_CAMPAIGN_LINK_H
#define G1_CAMPAIGN_LINK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GL_WORK = 260, GL_RESULT = 186, GL_META = 18, GL_JOB_SIZE = GL_WORK + GL_META,
    GL_RESULT_SIZE = GL_RESULT + GL_META, GL_QUEUE = 4, GL_HISTORY = 16,
    GL_ATTEMPTS = 3
};

enum gl_kind { GL_JOB = 1, GL_STARTED, GL_PROOF, GL_ACK };
enum gl_status { GL_ERROR = -1, GL_IDLE, GL_OK };
/* ADMITTED means the host took durable responsibility, never a pool receipt.
 * BUSY leaves the result unacknowledged. */
enum gl_verdict { GL_BUSY, GL_ADMITTED, GL_STALE, GL_INVALID, GL_DUP };
enum gl_event {
    GL_LAUNCH, GL_OBSERVED, GL_BLOCKED, GL_EXTRACT, GL_ENQUEUE, GL_FIRST,
    GL_RETRY, GL_EXPIRE, GL_CLEAR_UNSENT, GL_CLEAR_SENT, GL_RETIRE, GL_IGNORED,
    GL_EVENTS
};
struct gl_frame {
    uint32_t session, job, id;
    uint8_t kind, verdict;
    const uint8_t *data;
};

struct gl_slot {
    uint32_t job, id, last_tx;
    uint8_t attempts, data[GL_RESULT];
};
struct gl_mcu {
    uint32_t session, job, cutoff, last_id, retry_ticks;
    uint32_t count[GL_EVENTS], ack[GL_DUP + 1], ready_polls;
    uint8_t depth, peak, failed, saturated;
    struct gl_slot queue[GL_QUEUE];
    uint8_t current[GL_WORK];
    void *trace_ctx;
    void (*trace)(void *, enum gl_event, uint32_t job, uint32_t id, uint8_t depth);
};
struct gl_seen {
    uint32_t job, id;
    uint8_t verdict, data[GL_RESULT];
};
struct gl_host {
    uint32_t session, issued, cutoff, started, high_id;
    struct gl_seen seen[GL_HISTORY];
    struct gl_seen pending[GL_QUEUE]; /* BUSY slots outlive the terminal cache. */
};

typedef bool (*gl_launch_fn)(void *, const uint8_t work[GL_WORK]);
typedef bool (*gl_collect_fn)(void *, uint8_t result[GL_RESULT]);
typedef enum gl_verdict (*gl_admit_fn)(void *, uint32_t session, uint32_t job,
                                      uint32_t id, const uint8_t result[GL_RESULT]);

/* Frame boundary belongs to the serial adapter. Zero for unknown types. */
size_t gl_size(uint8_t kind);
uint16_t gl_crc(const uint8_t *p, size_t n);
/* Keep the separate header, slot body and trailer disjoint and
 * immutable until the last byte has been sent. */
void gl_proof_parts(uint8_t prefix[16], uint8_t trailer[2], uint32_t session,
                    uint32_t job, uint32_t id, const uint8_t data[GL_RESULT]);
bool gl_read(const uint8_t *, size_t, struct gl_frame *);
bool gl_inner(const uint8_t *, size_t);
void gl_write(uint8_t *out, uint8_t kind, uint8_t verdict, uint32_t session,
              uint32_t job, uint32_t id, const uint8_t *data);

/* Zero before starting a session. Consume complete frames before the next
 * feed. A lost-byte indication must reset this parser and censor coverage. */
struct gl_stream {
    uint32_t skipped, damaged;
    uint16_t used;
    uint8_t bytes[GL_JOB_SIZE];
};
/* Single serialized foreground owner, callbacks must not reenter.
 * Initialize both ends with a fresh nonzero session, never reuse it. */
bool gl_mcu_init(struct gl_mcu *, uint32_t session, uint32_t retry_ticks);
int gl_commit(struct gl_mcu *, const struct gl_frame *, gl_launch_fn, void *,
             uint8_t started[GL_META]);
int gl_capture(struct gl_mcu *, bool ready, gl_collect_fn, void *);
int gl_due(struct gl_mcu *,uint32_t,uint8_t *);
void gl_sent(struct gl_mcu *,uint8_t,uint32_t);
int gl_ack(struct gl_mcu *, const uint8_t *, size_t);

bool gl_host_init(struct gl_host *, uint32_t session);
int gl_job(struct gl_host *, const uint8_t work[GL_WORK], bool clean,
           uint8_t out[GL_JOB_SIZE]);
int gl_started(struct gl_host *, const uint8_t *, size_t);
int gl_receive(struct gl_host *, const uint8_t *, size_t, gl_admit_fn, void *,
               uint8_t ack[GL_META]);
#endif
