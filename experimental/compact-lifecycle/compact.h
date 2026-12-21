#ifndef COMPACT_FRAME_H
#define COMPACT_FRAME_H
#include "observer.h"
#include <stdbool.h>
#include <stddef.h>

enum { CL_BYTES=48 };
struct cl_mail { struct ll active,waiting; };
_Static_assert(sizeof(struct cl_mail)==80,"mailbox extent");
enum cl_store { CL_STOP=-1, CL_STORED, CL_REPLACED };
/* One synchronous foreground. The immutable session lives outside the recorder.
 * Supply LL_OPEN for an intermediate sample or the exact completed reset. */
bool cl_init(struct cl_mail *,uint32_t generation);
enum cl_store cl_capture(struct cl_mail *,unsigned reason);
bool cl_take(struct cl_mail *,uint32_t session,uint8_t frame[CL_BYTES]);

#ifndef CL_TX_ONLY
enum cl_result { CL_INVALID=-1, CL_REPEAT, CL_OPEN, CL_CENSORED, CL_CLOSED };
struct cl_totals {
    uint64_t segments,polls,positive,extracted,enqueued,first_tx,retries;
    uint64_t ack_sent,ack_unsent,clear_sent,clear_unsent,origin_unknown,origin_other;
    unsigned peak;
};
struct cl_reader {
    struct ll last;
    struct cl_totals reason[LL_MODE+1];
    uint32_t session,expected;
    uint64_t missing,invalid,repeated,censored;
    bool blind,finished,partial;
};
bool cl_begin(struct cl_reader *,uint32_t session,uint32_t initial_generation);
enum cl_result cl_read(struct cl_reader *,const uint8_t *,size_t);
/* Pass an independently verified last snapshot serial. This cannot prove
 * observation through shutdown or rule out an unreported final segment. */
bool cl_finish(struct cl_reader *,uint32_t high_water);
#endif
#endif
