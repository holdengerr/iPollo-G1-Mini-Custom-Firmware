/* Offline only. A compressed READY run contains one generation. Every
 * other frame carries at most two, so two entries per retained frame
 * suffice even with a missing prefix. No callback implies completeness. */
struct job_counts {
    uint32_t job,first,last,words[OBS_COUNTERS];
};
_Static_assert(GL_EVENTS==12 && OC_JOB==23 && OBS_COUNTERS==24,"counter format");
static bool add_counts(struct job_counts *jobs,unsigned *used,unsigned limit,
                       const struct obs_event *e) {
    unsigned i=*used;
    while (i && jobs[i-1].job!=e->job) --i;
    if (!i) {
        if (*used>=limit) return false;
        i=++*used;
        jobs[i-1].job=e->job;
        jobs[i-1].first=e->sequence;
    }
    struct job_counts *j=&jobs[i-1];
    j->last=e->sequence;
    if (e->event<GL_EVENTS) ++j->words[e->event];
    if (e->event==GL_RETIRE) ++j->words[OC_ACK_ADMITTED+e->verdict-GL_ADMITTED];
    if (e->event==GL_EVENTS+1) ++j->words[OC_CANCEL_FULL];
    return true;
}

static void counts_header(void) {
    puts("session,scope,job,first_event,last_event,snapshot_turn,callback_ns,"
         "launch,ready_observed,blocked,extract,enqueue,first_complete,retry,expire,"
         "clear_unsent,clear_sent,retire,ignored_ack,ready_polls,clean_full_drop,"
         "depth,peak,ack_admitted,ack_stale,ack_invalid,ack_duplicate,"
         "lost_events,lost_snapshots,defers,overwritten_packets,censored_reports");
}

static void print_counts(uint32_t session,const struct job_counts *j,
                         const struct obs_snapshot *s,uint64_t ns,
                         uint64_t lost,uint64_t gaps) {
    const uint32_t *w=j?j->words:s->words;
    if (j) printf("%u,job_observed,%u,%u,%u,,",session,j->job,j->first,j->last);
    else printf("%u,session_snapshot,%u,,%u,%u,%" PRIu64,session,w[OC_JOB],s->through,s->turn,ns);
    for (unsigned k=0;k<OC_JOB;k++) {
        putchar(',');
        if (!j || k<GL_EVENTS || k==OC_CANCEL_FULL ||
            (k>=OC_ACK_ADMITTED && k<=OC_ACK_DUP)) printf("%u",w[k]);
    }
    printf(",%" PRIu64 ",%" PRIu64 "\n",lost,gaps);
}
