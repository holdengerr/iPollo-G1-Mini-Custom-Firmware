#ifndef G1_RAIL_PROVIDER_H
#define G1_RAIL_PROVIDER_H
#include "bridge_owner.h"
#include "issue_reader.h"
#include "rail_service.h"

/* Mandatory custody, session, independent protection and monotonic deadline
 * check. The board supplies the earliest applicable exclusive end. */
typedef bool (*rail_lease)(void *,int,uint64_t *);
#include "rail_report.h"
struct rail_provider {
    struct rail_slot *sink;
    uint64_t epoch,generation;
    uint32_t session;
    struct rail_fault fault;
    struct bridge_owner attempt;
    struct g1_issue *history;
    struct rail_actor *actor;
    rail_lease lease;
    uint64_t delta, prior_end_ns;
    uint32_t last;
    int fd;
    bool failed;
};
/* Bind once before activation. Keep actor.ctx for tach, witness and lease.
 * History already belongs to this owner. Never establish a new baseline. */
struct g1_sense;
bool rail_confirmation_failed(struct rail_provider *,const struct g1_sense *,uint64_t completed,uint32_t session);
bool rail_bind(struct rail_provider *,struct rail_actor *,int,struct g1_issue *,rail_lease);
bool rail_trace(struct rail_provider *,int fd,unsigned words,uint64_t by_ms);
bool rail_observed(struct rail_provider *,uint64_t seq,bool idle);
#endif
