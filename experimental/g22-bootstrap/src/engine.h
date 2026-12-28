#ifndef G1_ENGINE_H
#define G1_ENGINE_H

#include <stdbool.h>
#include <stdint.h>

enum { G1_WORK_BYTES = 260, G1_RESULT_BYTES = 186 };
enum g1_status { G1_OK, G1_HELD, G1_FRAME, G1_IO, G1_TIMEOUT, G1_REPLACED, G1_STALE, G1_RECOVERY, G1_QUEUE };
enum g1_boundary { G1_TICK, G1_TICK_REPLACED, G1_TICK_STALE, G1_TICK_RECOVERY };

/* The only implementation supplied is the offline fixture. */
struct g1_fixture {
    void *context;
    bool (*read_word)(void *, uint32_t, uint32_t *);
    bool (*write_word)(void *, uint32_t, uint32_t);
    enum g1_boundary (*wait_ready_turn)(void *, unsigned);
};

struct g1_result {
    uint8_t frame[G1_RESULT_BYTES];
    uint32_t epoch;
    bool pending;
};

enum g1_status g1_execute(const uint8_t work[G1_WORK_BYTES], const struct g1_fixture *,
                          bool initialized_clean, uint32_t epoch, unsigned poll_limit,
                          uint8_t result_node, const uint8_t telemetry[4], struct g1_result *);
bool g1_ack(struct g1_result *, uint32_t epoch, const uint8_t ack[8]);
#endif
