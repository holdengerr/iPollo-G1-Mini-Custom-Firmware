#ifndef G1_BRIDGE_OWNER_H
#define G1_BRIDGE_OWNER_H
#include "core_bus.h"

/* A fresh zeroed object owns exactly one attempt. The parent keeps the
 * selected FD and exclusive lock, supervises each call and accounts for
 * every command attempt independently, including an ambiguous write. */
struct bridge_owner {
    struct core_bus bus;
    uint64_t whole_sample_begin_ms, absolute_end_ms;
    uint64_t prepare_begin_ns, prepare_end_ns;
    uint64_t issue_begin_ns, issue_end_ns;
    uint64_t fetch_begin_ns, fetch_end_ns;
    bool failed;
};

/* CLOCK_MONOTONIC. Start includes any acquisition and preparation. The end
 * is exclusive and fixed for the entire sample. A false return is terminal.
 * The caller waits for settlement outside this helper while servicing guards.
 * The fetch interval brackets host readback, not the regulator conversion. */
bool bo_prepare(struct bridge_owner *, int already_selected_exclusive_fd,
                uint64_t whole_sample_begin_ms, uint64_t absolute_end_ms);
bool bo_issue(struct bridge_owner *, uint32_t word);
bool bo_fetch(struct bridge_owner *, uint32_t *out);
#endif
