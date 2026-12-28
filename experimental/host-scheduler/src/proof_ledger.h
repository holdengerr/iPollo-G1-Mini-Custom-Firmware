#ifndef G1_PROOF_LEDGER_H
#define G1_PROOF_LEDGER_H
#include "admission.h"

/* A single process and serialized foreground caller owns each handle.
 * Only pass proof frames already validated and authorized by admission.
 * Session IDs must remain unique across restarts. No implicit rollover. */
enum { PL_MAX = 16384, PL_HEADER = 24, PL_ROW = 512 };
struct pl_ledger;
/* The on-disk verdict covers initial verification only. A completed sync
 * cannot prove final admission, ACK emission or a pool submission. */
enum pl_release { PL_PENDING, PL_READY, PL_REVOKED, PL_HISTORICAL };
struct pl_record {
    struct ad_job job;
    enum pl_release release; /* live disposition, historical after reopen */
    uint32_t proof_id;
    enum gl_verdict verdict;
    uint8_t proof[GL_RESULT];
};

/* create=true requires a new file. false requires a complete existing file
 * with the original limit. The caller supplies a private, stable directory. */
struct pl_ledger *pl_open(const char *path, unsigned limit, bool create);
/* Opt in when opening a fresh reactor. Only the reactor calls the ledger.
 * pl_close may join a blocked writer and belongs outside safety servicing. */
bool pl_async(struct pl_ledger *);
bool pl_inflight(const struct pl_ledger *);
int pl_wait_fd(const struct pl_ledger *);
int pl_collect(struct pl_ledger *);
void pl_revoke(struct pl_ledger *);
int pl_close(struct pl_ledger *);
bool pl_failed(const struct pl_ledger *);
unsigned pl_count(const struct pl_ledger *);
bool pl_get(const struct pl_ledger *, unsigned index, struct pl_record *out);

/* ad_commit callback. GL_BUSY + pl_failed means stop immediately, no ACK.
 * Only newly appended GL_ADMITTED rows transfer new responsibility. */
enum gl_verdict pl_commit(void *, const struct ad_job *, uint32_t proof_id,
                          const uint8_t result[GL_RESULT]);
bool pl_parked(const struct pl_ledger *);
#endif
