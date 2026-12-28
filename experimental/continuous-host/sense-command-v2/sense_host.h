#ifndef G1_SENSE_HOST_H
#define G1_SENSE_HOST_H
#include <stdbool.h>
#include <stdint.h>

enum g1_sense_result { G1_SENSE_FAULT=-1, G1_SENSE_PRIME=0, G1_SENSE_READY=1 };
enum g1_sense_reason {
    G1_SENSE_VALID, G1_SENSE_UNPRIMED, G1_SENSE_INITIAL, G1_SENSE_BUSY,
    G1_SENSE_IDENTITY, G1_SENSE_TIME, G1_SENSE_IO, G1_SENSE_ORDER,
    G1_SENSE_DATA, G1_SENSE_COMMAND
};
struct g1_sense_transfer {
    uint64_t pointer_ns, pointer_end_ns, read_ns, read_end_ns;
    int pointer_rc, pointer_errno, read_rc, read_errno; /* -2 if not attempted */
    uint32_t address, word;
};
struct g1_sense_trace {
    uint64_t begin_ns, end_ns;
    unsigned used;
    int clock_errno;
    struct g1_sense_transfer transfer[14];
};
struct g1_sense {
    /* Last stable pair. Use as a new permission input ONLY on READY. */
    uint64_t floor_ns;
    uint32_t seq, phase, commands;
    uint16_t bcd;
    enum g1_sense_reason reason;
    struct g1_sense_trace trace; /* Last attempt. Preserve before next call. */

    /* Single serialized caller. Zero initialize before a fresh trial. */
    uint64_t epoch, stable_ns, last_ns, first_ns;
    uint32_t session, highest, high_commands, observed_seq, observed_phase;
    uint16_t observed_bcd;
    int fd;
    bool failed;
};

/* Borrow the same selected and locked FD throughout a verified external
 * epoch. end_ns is the exclusive CLOCK_MONOTONIC deadline authorized by
 * the independent owner. No implicit polling, retry, or reauthorization. */
enum g1_sense_result g1_sense_take(struct g1_sense *,int locked_fd,
    uint64_t epoch,uint32_t session,uint64_t end_ns);
#endif
