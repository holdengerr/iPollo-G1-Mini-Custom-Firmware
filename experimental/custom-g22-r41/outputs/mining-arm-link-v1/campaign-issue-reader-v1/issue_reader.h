#ifndef G1_ISSUE_READER_H
#define G1_ISSUE_READER_H
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* Zero once per independently authorized trial. Keep the verified sysfs
 * descriptor open, immutable and private to this serialized owner. */
struct g1_issue {
    uint64_t fs, ino, probe_ns, total, baseline, commands, faults, writer_changes;
    pid_t owner;
    int fd;
    bool bound, failed;
};

/* First call after the owner's authorized pointer read requires delta 0.
 * Subsequent deltas are cumulative from that baseline. False is terminal
 * and leaves the output untouched. Never reuse an earlier sequence. */
bool g1_issue_read(struct g1_issue *,int fd,pid_t owner,uint64_t expected_delta,
                   uint64_t *bridge_seq);
#endif
