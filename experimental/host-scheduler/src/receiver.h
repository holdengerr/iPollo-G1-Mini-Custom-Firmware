#ifndef G1_RECEIVER_H
#define G1_RECEIVER_H
#include "admission.h"

enum { RX_PAGE = 56 };
enum rx_kind { RX_A4, RX_STATUS, RX_START, RX_REPEAT, RX_RESULT, RX_TRACE, RX_THERMAL };
struct rx_launch {
    uint32_t job, cutoff;
    uint16_t sensor_bcd;
    bool confirmed;
};
struct receiver {
    struct rx_launch launches[AD_JOBS];
    uint32_t session, issued, pending, last_started;
    uint64_t now, began, last_status, deadline, gap;
    bool failed, a4;
    uint32_t thermal_seq, thermal_turn, thermal_sent, thermal_gaps;
    uint16_t thermal_bcd;
    uint64_t thermal_arrival;
    uint16_t size, used;
    uint8_t bytes[GL_RESULT_SIZE];
    void *context;
    bool (*deliver)(void *, enum rx_kind, const uint8_t *, size_t);
};
/* Serialize writes and ticks. Supply monotonic milliseconds and an externally
 * qualified maximum interval between status samples. A false return is sticky. */
bool rx_init(struct receiver *, uint32_t session, uint64_t now, uint64_t max_gap,
             bool (*deliver)(void *, enum rx_kind, const uint8_t *, size_t), void *);
bool rx_issue(struct receiver *, const uint8_t job[GL_JOB_SIZE], uint64_t now);
bool rx_tick(struct receiver *, uint64_t now);
bool rx_byte(struct receiver *, uint8_t byte, uint64_t now);
#endif
