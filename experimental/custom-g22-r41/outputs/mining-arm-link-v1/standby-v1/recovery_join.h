#ifndef G1_RECOVERY_JOIN_H
#define G1_RECOVERY_JOIN_H
#include "owner.h"
/* Fresh zeroed table per foreground session. MCU proof IDs increase across
 * launches. A delayed older ID cannot replace the newer slot occupant. */
enum recovery_kind { RJ_EXTRACT, RJ_ACCEPT, RJ_REJECT, RJ_STALE };
enum { RJ_SLOTS=64 };
struct recovery_entry {
    uint64_t difficulty;
    uint32_t proof,job;
    unsigned char reply;
    bool extraction,invalid;
};
struct recovery_join { struct recovery_entry entries[RJ_SLOTS]; };
static inline void recovery_join_note(struct recovery_summary *s,struct recovery_join *j,
        uint32_t job,uint32_t proof,enum recovery_kind kind,uint64_t difficulty) {
    if (!job || !proof) { ++s->conflicts; return; }
    struct recovery_entry *e=&j->entries[proof%RJ_SLOTS];
    if (proof<e->proof) { ++s->displaced; return; }
    if (proof!=e->proof) {
        if (e->proof && !(e->extraction && e->reply)) ++s->displaced;
        *e=(struct recovery_entry){.proof=proof,.job=job};
    }
    if (e->invalid || e->job!=job || (kind==RJ_EXTRACT ? e->extraction : e->reply!=0)) {
        e->invalid=true;
        ++s->conflicts;
        return;
    }
    if (kind==RJ_EXTRACT) e->extraction=true;
    else {
        e->reply=kind;
        e->difficulty=difficulty;
    }
    if (!e->extraction || !e->reply) return;
    if (e->reply==RJ_ACCEPT) {
        ++s->accepted;
        s->accepted_difficulty+=e->difficulty;
    } else if (e->reply==RJ_STALE) ++s->stale;
    else ++s->rejected;
}
#endif
