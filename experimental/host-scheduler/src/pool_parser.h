#ifndef G1_CAMPAIGN_POOL_PARSER_H
#define G1_CAMPAIGN_POOL_PARSER_H
#include "pool.h"

enum { GPP_MAX_LINE=1024, GPP_MAX_REPLY=512 };
enum gpp_kind { GPP_INVALID, GPP_LOGIN, GPP_TEMPLATE, GPP_JOB,
                GPP_ACCEPT, GPP_REJECT, GPP_STALE };
struct gpp_message {
    enum gpp_kind kind;
    char id[11];
    bool clean_present, clean;
    struct gp_job job;
};

/* One complete message, excluding CR and LF. No references into the input
 * survive. Caller owns framing, outstanding IDs, connection and job policy.
 * Pool, assignment, deadline and seed remain unset after parsing. */
bool gpp_parse(const char *line, size_t len, struct gpp_message *out);
#endif
