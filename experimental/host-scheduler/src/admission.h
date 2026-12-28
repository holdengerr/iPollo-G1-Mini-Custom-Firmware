#ifndef G1_ADMISSION_H
#define G1_ADMISSION_H
#include "link.h"

/* This owner serializes job changes, proof checks and queue admission. Pool
 * submission moves to a separate owner, which must recheck job eligibility. */
enum { AD_JOBS = 240 };
struct ad_job {
    uint32_t session, id, epoch, height, deadline_ms;
    uint64_t difficulty, pool, assignment;
    bool started;
    uint8_t work[GL_WORK];
};
typedef enum gl_verdict (*ad_commit)(void *, const struct ad_job *, uint32_t,
                                     const uint8_t result[GL_RESULT]);
struct admission {
    struct gl_host link;
    struct ad_job jobs[AD_JOBS];
    uint32_t epoch, height, now_ms;
    unsigned wrong, ambiguous, stale, queued, unconfirmed, same_assignment;
    ad_commit commit;
    void *sink;
};

bool ad_init(struct admission *, uint32_t session, ad_commit, void *);
int ad_issue(struct admission *, const uint8_t work[GL_WORK], uint32_t epoch,
             uint32_t height, uint64_t difficulty, uint32_t expires_ms,
             uint64_t pool, uint64_t assignment, bool clean, uint8_t out[GL_JOB_SIZE]);
int ad_started(struct admission *, const uint8_t *, size_t);
bool ad_current(const struct admission *, const struct ad_job *);
enum gl_verdict ad_verify(void *, uint32_t, uint32_t, uint32_t, const uint8_t *);
bool ad_preview(struct admission *,uint32_t,uint32_t,uint32_t,const uint8_t *);
#endif
