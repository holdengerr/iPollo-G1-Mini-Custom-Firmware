#ifndef G1_ONE_WORK_H
#define G1_ONE_WORK_H

#include "engine.h"
#include <stddef.h>

enum work_phase { WORK_HELD, WORK_INPUT, WORK_COMPLETE_INPUT, WORK_RUNNING,
                  WORK_RESULT, WORK_PUBLISHING, WORK_ACK, WORK_DONE, WORK_STOPPED };
enum work_stop { STOP_NONE, STOP_LENGTH, STOP_REPLACEMENT, STOP_GENERATION,
                 STOP_BACKEND, STOP_PUBLISH, STOP_ACK, STOP_INTERRUPTED, STOP_TIMEOUT };

/* Supplied by a single serialized owner. An epoch is a software tag, not an ASIC tag.
 * A physical implementation must independently establish the clean ASIC boundary. */
struct work_control {
    void *context;
    struct g1_fixture bus;
    bool (*owns_epoch)(void *, uint32_t);
    bool (*publish_frame_once)(void *, const uint8_t *, size_t);
};

struct work_session {
    uint8_t input[G1_WORK_BYTES];
    size_t input_size;
    uint32_t epoch;
    enum work_phase phase;
    enum work_stop stop;
    enum g1_status engine_status;
    struct g1_result result;
};

bool work_open(struct work_session *, uint32_t epoch, bool qualified_boundary);
bool work_feed(struct work_session *, uint32_t epoch, const uint8_t *, size_t);
bool work_run(struct work_session *, const struct work_control *, unsigned, uint8_t, const uint8_t[4]);
bool work_publish(struct work_session *, const struct work_control *, uint32_t);
bool work_ack(struct work_session *, const struct work_control *, uint32_t, const uint8_t *, size_t);
void work_interrupt(struct work_session *);
void work_expire(struct work_session *);

#endif
