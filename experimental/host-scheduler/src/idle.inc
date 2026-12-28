/* Query scheduling is opt-in. No timer creates evidence. A missed
 * opportunity never allocates an ID or resets an older deadline. */
enum { QUERY_PERIOD=400 };
static bool idle_for_query(struct nr *r)
{
    const struct dispatch *d=&r->gate.serial;
    const struct scheduler *s=d->schedule;
    const struct tq_host *q=&r->gate.query;
    const struct receiver *rx=&host(r)->serial;
    return !r->used && !rx->used && !rx->pending && rx->last_started &&
        rx->issued==rx->last_started && s->authenticated && s->current.assignment &&
        !s->waiting_job && !refresh(s,now(r)) && !r->serial_by && !r->pool_by &&
        !r->template_due && !r->control_by && !r->line_by &&
        !host(r)->count && !d->ack_by && !d->awaiting_start &&
        !d->core_due && !d->core_active && !r->gate.supervisor.pending &&
        !d->draining && !r->drain_by && q->issued==q->received;
}

/* Called by the shared emitter only after its last permission check.
 * A zero result is a missed opportunity, never a successful write. */
static int query_writable(struct nr *r)
{
    if ((r->renew_by && now(r)>r->renew_by) || !idle_for_query(r)) return 0;
    struct pollfd p[]={{r->pool,POLLIN|POLLRDHUP,0},
                       {r->uart_in,POLLIN,0},{r->uart_out,POLLOUT,0}};
    int rc=poll(p,3,0);
    if (rc<0) return errno==EINTR?0:-1;
    for (int i=0;i<3;i++)
        if (p[i].revents&(POLLHUP|POLLERR|POLLNVAL|POLLRDHUP)) return -1;
    if (p[0].revents || p[1].revents) return 0;
    if (p[2].revents&POLLOUT) return 1;
    ++r->stats.query_pressure;
    return 0;
}
