#ifndef G1_RAIL_SPLIT_H
#define G1_RAIL_SPLIT_H
#include "thermal.h"

/* Existing sole owner must hold the mailbox continuously, verify idle,
 * preserve the baseline and verify DATA0 clear before calling rs_issue.
 * On ACTIVE reserve sd_core first. issue returns true only on successful
 * command completion and must publish the updated sequence to the existing
 * evidence source. read_data checks the same request and mailbox idle.
 * Neither callback may re-enter the reactor. Use rs_read during service
 * until SD_OK. SD_ERROR is terminal even after a failed physical call. */
int rs_issue(struct tg *,uint32_t baseline,bool clear_verified,
             bool (*issue)(void *,uint32_t),void *);
int rs_read(struct tg *,bool (*read_data)(void *,uint32_t *),void *);
#endif
