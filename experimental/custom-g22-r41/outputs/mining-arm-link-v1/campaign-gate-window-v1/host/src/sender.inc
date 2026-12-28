static bool send_query(struct nr *r)
{
    struct tq_host next=r->gate.query;
    if (!next.session) {
        next.session=host(r)->serial.session;
        next.sequence=r->gate.selected;
    }
    uint8_t req[GL_META];
    if (!tq_issue(&next,now(r),req)) return stop(r,NR_GUARD);
    uint64_t prior=r->frame;
    if (!emit(r,OUT_QUERY,req,sizeof req)) return false;
    if (r->frame==prior) {
        if (!r->renew_by) ++r->stats.query_missed;
        return check(r);
    }
    /* The serial frame now belongs to the drain owner. No other TX
     * or RX callback may intervene before completion is registered. */
    if (!check(r)) return false;
    if (!tq_written(&next,now(r),sizeof req)) return stop(r,NR_GUARD);
    r->gate.query=next;
    return true;
}

/* The original period stays authoritative. This short inclusive window
 * permits a single attempt when an in-progress observer packet validates.
 * No polling loop, new authorization, timer extension or stored bytes. */
enum { OBS_RENEW_WINDOW=16 };

static bool opportunity(struct nr *r,bool complete)
{
    struct native_host *h=host(r);
    if (!r->query_at) {
        r->renew_by=0;
        return true;
    }
    if (r->renew_by && now(r)>r->renew_by) {
        ++r->stats.renew_lapsed;
        r->renew_by=0;
    }
    if (now(r)<r->query_at) {
        if (!r->renew_by || h->monitor.packet==r->renew_packet) return true;
        /* A validated packet ended. Even a conflict consumes this attempt.
         * Leave renew_by visible to the emitter's last readiness check. */
        ++r->stats.renew_checks;
        uint64_t before=r->frame;
        bool ok=!complete || !idle_for_query(r) || send_query(r);
        if (ok && r->frame!=before) ++r->stats.renew_sent;
        r->renew_by=0;
        return ok;
    }
    r->stats.query_skipped+=(now(r)-r->query_at)/QUERY_PERIOD;
    r->query_at=now(r)+QUERY_PERIOD;
    ++r->stats.query_attempts;
    if (!complete || !idle_for_query(r)) {
        ++r->stats.query_missed;
        const struct receiver *rx=&h->serial;
        const struct tq_host *q=&r->gate.query;
        if (r->renew_observer && !complete && rx->used>=2 && rx->bytes[0]==0xd5 && rx->bytes[1]==0x76 &&
            q->received && q->issued==q->received) {
            r->renew_packet=h->monitor.packet;
            r->renew_by=now(r)+OBS_RENEW_WINDOW;
            ++r->stats.renew_deferred;
        }
        return true;
    }
    return send_query(r);
}
