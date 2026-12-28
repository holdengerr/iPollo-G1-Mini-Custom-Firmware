#ifndef G1_TRANSFER_H
#define G1_TRANSFER_H
#include "images.h"
#include "owner.h"

/* Borrowed immutable bundle. Keep this zero-initialized object at a stable
 * address until completion or revocation. No reset, release or bus ownership. */
enum tx_phase { TX_EMPTY, TX_WORDS, TX_WRITTEN, TX_READING, TX_VERIFIED, TX_FAILED };
struct loader_tx {
    struct restart_image image;
    const struct owner *owner;
    uint64_t epoch,transition,last;
    uint32_t session;
    enum tx_phase phase;
    unsigned region,offset,reads;
    uint32_t receipt[6];
};
typedef int (*send_word)(void *,const unsigned char [8]);
bool tx_prepare(struct loader_tx *,struct owner *,const struct session_image *);
enum tx_phase tx_step(struct loader_tx *,send_word,void *);
struct crc_observation { uint32_t value[4]; unsigned present; };
struct crc_result { unsigned missing, mismatch, matched; };
/* Bit order: app code, app data, loader code, loader data. No boot inference. */
struct crc_result tx_compare(const struct loader_tx *,const struct crc_observation *);
/* One pre-A4 read per call. Only after independent release and ready evidence. */
typedef bool (*receipt_read)(void *,uint32_t,uint32_t *);
enum tx_phase tx_receipt(struct loader_tx *,receipt_read,void *);
#endif
