#ifndef G1_ASYNC_CORE_H
#define G1_ASYNC_CORE_H

#include <stdbool.h>
#include <stdint.h>

enum { ASYNC_WORK_BYTES = 260, ASYNC_RESULT_BYTES = 186, ASYNC_ACK_BYTES = 8 };
enum async_phase { ASYNC_IDLE, ASYNC_RUNNING, ASYNC_ACK_PENDING, ASYNC_FAULT };
enum async_result_class { ASYNC_NEW_ONLY, ASYNC_OLD_ONLY, ASYNC_AMBIGUOUS };

/* Source-only control seam. stage_run must preserve the reviewed 64-write,
 * progress-read, RUN sequence; collect must read 44 words then clear READY.
 * No callback implementation in this package touches a physical device. */
struct async_ops {
    void *context;
    bool (*stage_run)(void *, const uint8_t[ASYNC_WORK_BYTES]);
    bool (*work_accept_reply)(void *, uint32_t generation);
    bool (*ready)(void *, bool *);
    bool (*ready_snapshot)(void *);
    bool (*collect)(void *, uint8_t[ASYNC_RESULT_BYTES]);
    bool (*send)(void *, const uint8_t[ASYNC_RESULT_BYTES]);
    bool (*thermal_ok)(void *);
    void (*event)(void *, uint32_t generation, unsigned event_code);
};

struct async_core {
    enum async_phase phase;
    uint32_t generation;
    uint32_t previous_generation;
    bool has_previous;
    bool replacement_unfenced;
    uint8_t current[ASYNC_WORK_BYTES];
    uint8_t previous[ASYNC_WORK_BYTES];
    struct async_ops ops;
};

enum { ASYNC_EVENT_ARM = 1, ASYNC_EVENT_RUN = 2, ASYNC_EVENT_RESULT = 3,
       ASYNC_EVENT_DONE = 4, ASYNC_EVENT_FAULT = 5, ASYNC_EVENT_RECEIVED = 6 };

void async_init(struct async_core *, const struct async_ops *);
bool async_accept_work(struct async_core *, uint32_t generation,
                       const uint8_t work[ASYNC_WORK_BYTES]);
bool async_poll_once(struct async_core *);
bool async_capture_ready_once(struct async_core *);
bool async_accept_ack(struct async_core *, const uint8_t ack[ASYNC_ACK_BYTES]);
enum async_result_class async_classify_result(bool validates_current,
                                              bool validates_previous);

#endif
