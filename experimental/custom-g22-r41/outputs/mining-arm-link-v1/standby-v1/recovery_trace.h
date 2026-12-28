#ifndef G1_RECOVERY_TRACE_H
#define G1_RECOVERY_TRACE_H
#include "recovery_join.h"
#include "link.h"
#include "observe.h"

/* Only decoded obs_read reports from one activation. E_RESCUE is GL_EVENTS
 * in campaign_engine.h. Never infer a recovery from another event's byte.
 * An extraction is a host-observed MCU event, not proof verification. */
static inline void recovery_trace(struct recovery_summary *s,struct recovery_join *join,const struct obs_report *r) {
    if (r->censor || r->first_missing || r->n>OBS_RUN_MAX) {
        s->gap=true;
        if (s->pending) ++s->interrupted;
        s->pending=false;
        if (r->n>OBS_RUN_MAX) return;
    }
    for (unsigned i=0;i<r->n;i++) {
        const struct obs_event *e=&r->events[i];
        if (e->event==GL_EVENTS) {
            if (s->pending) ++s->superseded;
            ++s->observed;
            s->job=e->job;
            s->turn=e->turn;
            s->sequence=e->sequence;
            s->last_extract_turn=s->last_extract_id=0;
            s->pending=true;
        } else if (s->pending && e->event==GL_LAUNCH) {
            ++s->superseded;
            s->pending=false;
        } else if (s->pending && e->event==GL_EXTRACT) {
            if (e->job!=s->job || e->turn<s->turn || !e->id) {
                ++s->interrupted;
                s->gap=true;
            } else {
                ++s->paired;
                recovery_join_note(s,join,e->job,e->id,RJ_EXTRACT,0);
                s->last_extract_turn=e->turn;
                s->last_extract_id=e->id;
            }
            s->pending=false;
        }
    }
}
#endif
