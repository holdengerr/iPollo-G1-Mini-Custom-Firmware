#ifndef NR_BOUND_H
#define NR_BOUND_H
#include "output.h"

/* Local synchronous OUT_SUBMIT callback payload only. Keep the immutable
 * assignment and the exact pending request with the serialized line through
 * the last permission check. Never enqueue these stack-backed references. */
struct nr_submit {
    struct gp_receipt receipt;
    struct ad_job job;
    const char *line;
    size_t length;
};
#endif
