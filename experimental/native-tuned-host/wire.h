#ifndef TUNED_HOST_WIRE_H
#define TUNED_HOST_WIRE_H
#include <stdbool.h>
#include <stdint.h>

/* Installed tuned G22 protocol only. No R5 session envelope. */
enum { TW_WORK=260, TW_PROOF=186, TW_SHORT=8 };
extern const uint8_t tw_ack[TW_SHORT], tw_nack[TW_SHORT], tw_algo[TW_SHORT];
struct tw_frame {
    uint8_t bytes[TW_PROOF],type;
    unsigned len;
    uint64_t read_ns; /* Time host read the last byte, not acquisition time. */
    uint16_t code;    /* CMD03 sensor 0 raw decimal code. No Celsius conversion. */
    bool sensor_valid; /* Nonzero packed digits only. Check heat and age separately. */
};
struct tw_rx {
    uint64_t valid,crc_bad,discarded,partial;
    uint64_t last_ns,partial_since,capture[TW_PROOF];
    unsigned used;
    uint8_t buf[TW_PROOF];
};
/* Start with a zeroed tw_rx. One host monotonic read timestamp per batch.
 * 1 = valid frame (reserve queue capacity before replying to CMD04).
 * 2 = CRC-bad CMD04 (bad reply only, never admit this frame).
 * 0 = no event. -1 = caller fault. Drain to zero after either event and
 * during quiet polls. Never stamp a recovered frame as a new observation. */
int tw_feed(struct tw_rx *,uint8_t byte,uint64_t monotonic_ns,struct tw_frame *);
int tw_drain(struct tw_rx *,uint64_t monotonic_ns,struct tw_frame *);
bool tw_work(uint8_t out[TW_WORK],const uint8_t header[238],const uint8_t seed[8],unsigned lane);
#endif
