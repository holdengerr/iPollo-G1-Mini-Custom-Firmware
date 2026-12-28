#ifndef G1_OUTPUT_H
#define G1_OUTPUT_H
#include "controller.h"

/* The independent supervisor owns cooling and permission to run. Its current
 * verdict must include the most recent successful PWM and temperature check.
 * Last operation before output reevaluates both the verdict and host leases.
 * emit performs one bounded complete write. Partial delivery is terminal. */
enum output_kind { OUT_JOB, OUT_ACK, OUT_SUBMIT, OUT_QUERY };
struct output {
    struct native_host *host;
    void *ctx;
    uint64_t (*clock)(void *);
    bool (*permitted)(void *);
    bool (*emit)(void *, enum output_kind, const void *, size_t);
};

bool out_job(struct output *, const uint8_t wire[GL_JOB_SIZE]);
int out_result(struct output *);
enum gp_action out_submit(struct output *);
#endif
