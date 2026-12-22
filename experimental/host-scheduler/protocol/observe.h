#ifndef G1_OBSERVE_H
#define G1_OBSERVE_H
#include <stdint.h>

enum {
    OBS_RUN = 128, OBS_RUN_MAX = 64, OBS_BYTES = 56, OBS_COUNTERS = 24, OBS_PAGES = 3, OBS_PERIOD = 256,
    OBS_INTERVAL = 16384, OBS_SNAPSHOT_TTL = 2048, OBS_EVENT_TTL = 106496
};
enum obs_field {
    OC_READY_POLLS = 12, OC_CANCEL_FULL, OC_DEPTH, OC_PEAK,
    OC_ACK_ADMITTED, OC_ACK_STALE, OC_ACK_INVALID, OC_ACK_DUP,
    OC_LOST_EVENTS, OC_LOST_SNAPSHOTS, OC_DEFERS, OC_JOB
};

struct obs_export {
    uint32_t packet, through, lost_events, lost_snapshots, defers;
    uint32_t snap_turn, snap_seq, words[OBS_COUNTERS];
    uint8_t page, gap;
};
struct obs_event {
    uint32_t sequence, turn, job, id;
    uint8_t event, depth, rescues, verdict;
};
struct obs_snapshot {
    uint32_t turn, through, words[OBS_COUNTERS];
};
struct obs_reader {
    uint32_t session, packet, event, last_snapshot;
    uint32_t lost_packets, lost_events, broken_snapshots;
    uint8_t pending, censored;
    struct obs_event last;
    struct obs_snapshot assembling;
};
struct obs_report {
    uint32_t first_missing, last_missing;
    uint8_t n, snapshot_ok, censor;
    struct obs_event events[OBS_RUN_MAX];
    struct obs_snapshot snapshot;
};

/* One serialized receiver, fresh zeroed state with session set. Dispatcher
 * provides a complete record. Return -1 on corrupt, 0 for foreign/replayed
 * frames and 1 on consumption. Individual reports can represent partial pages. */
int obs_read(struct obs_reader *, const uint8_t *, unsigned, struct obs_report *);
#endif
