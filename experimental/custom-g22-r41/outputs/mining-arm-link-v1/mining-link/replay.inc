/* Post-release only. Validate all retained packets before emitting any rows.
 * MCU ticks describe decisions, RUN checks and observed motion, not stall onset. */
#include <stdlib.h>
static bool field(const char **p,const char *prefix,uint64_t *n) {
    size_t k=strlen(prefix);
    if (strncmp(*p,prefix,k)) return false;
    *p+=k;
    if (**p<'0'||**p>'9') return false;
    *n=0;
    do {
        unsigned digit=*(*p)++-'0';
        if (*n>(UINT64_MAX-digit)/10) return false;
        *n=*n*10+digit;
    } while (**p>='0'&&**p<='9');
    return true;
}

#include "counts.inc"
static int replay_obs(FILE *in,bool counts) {
    char line[192],tail[4];
    const char *p=line;
    uint64_t session,seen,lost,censored;
    if (!fgets(line,sizeof line,in)) return 1;
    /* Earlier firmware can place a periodic sample after a launch. */
    bool boundaries=!strncmp(line,"G1OBS2 ",7);
    if (!field(&p,boundaries?"G1OBS2 session=":"G1OBS1 session=",&session) || !session || session>UINT32_MAX ||
        !field(&p," seen=",&seen) || !field(&p," overwritten=",&lost) ||
        !field(&p," censored_reports=",&censored) || strcmp(p,"\n") ||
        lost!=(seen>4096?seen-4096:0) || censored>seen) return 1;
    unsigned n=(unsigned)(seen-lost);
    uint8_t (*rows)[64]=calloc(n?n:1,64);
    if (!rows) return 1;
    struct job_counts *jobs=counts?calloc(n?2*n:1,sizeof *jobs):NULL;
    unsigned used=0;
    int rc=1;
    if (counts && !jobs) goto done;
    if (fread(rows,64,n,in)!=n || fread(tail,1,4,in)!=4 || memcmp(tail,"END\n",4) ||
        fgetc(in)!=EOF || ferror(in)) goto done;
    for (unsigned emit=0;emit<2;emit++) {
        struct obs_reader r={.session=(uint32_t)session};
        struct obs_event decision={0},run={0},begin={0},raw={0};
        struct obs_event graph_end={0},motion={0},launch={0};
        uint32_t last_value=0,last_start=0;
        uint64_t last=0,gaps=0;
        if (emit && counts) counts_header();
        else if (emit) puts("session,callback_ns,packet,censor,missing_from,missing_to,sequence,turn,job,event,id_or_tick,depth,rescues,verdict_or_phase,decision_to_run_ms,run_to_motion_ms,run_job,graph_start_tick,graph_end_tick,raw40,phase_at_start,motion_raw40,advance_from_motion_lower_ms,advance_from_motion_upper_ms,graph_boundary");
        for (unsigned i=0;i<n;i++) {
            uint64_t ns=0;
            for (int j=7;j>=0;j--) ns=(ns<<8)|rows[i][j];
            struct obs_report report;
            if (!ns || ns<last || obs_read(&r,rows[i]+8,OBS_BYTES,&report)!=1) goto done;
            last=ns;
            if (report.censor || report.first_missing) {
                ++gaps;
                motion.sequence=graph_end.sequence=launch.sequence=0;
                begin.sequence=raw.sequence=0;
                decision.sequence=run.sequence=0;
            }
            if (!emit) {
                if (counts) for (unsigned k=0;k<report.n;k++)
                    if (!add_counts(jobs,&used,2*n,&report.events[k])) goto done;
                continue;
            }
            if (counts) {
                if (report.snapshot_ok)
                    print_counts(r.session,NULL,&report.snapshot,ns,lost,censored);
                continue;
            }
            printf("%u,%" PRIu64 ",%u,%u,%u,%u",r.session,ns,r.packet,report.censor,
                   report.first_missing,report.last_missing);
            if (!report.n) puts(",,,,,,,,,,,,,,,,,,,");
            for (unsigned k=0;k<report.n;k++) {
                struct obs_event e=report.events[k];
                if (k) printf("%u,%" PRIu64 ",%u,0,0,0",r.session,ns,r.packet);
                printf(",%u,%u,%u,%u,%u,%u,%u,%u,",e.sequence,e.turn,e.job,e.event,
                       e.id,e.depth,e.rescues,e.verdict);
                if (e.event==GL_EVENTS+4) {
                    decision=e;
                    run.sequence=0;
                } else if (e.event==GL_EVENTS) {
                    if (decision.sequence && decision.job==e.job && decision.turn==e.turn &&
                        e.sequence-decision.sequence==1 &&
                        e.rescues==(decision.rescues==255?1:decision.rescues+1) &&
                        e.id>=decision.id) printf("%u",e.id-decision.id);
                    decision.sequence=0;
                    run=e;
                }
                putchar(',');
                if (e.event==GL_EVENTS+3 && run.sequence && run.rescues==e.rescues &&
                    e.id>=run.id) printf("%u,%u",e.id-run.id,run.job);
                else putchar(',');
                bool at_motion=e.event==GL_EVENTS+3 && run.sequence &&
                    run.rescues==e.rescues && run.job==e.job && e.id>=run.id &&
                    graph_end.sequence && e.sequence-graph_end.sequence==1 &&
                    graph_end.turn==e.turn && graph_end.job==e.job &&
                    graph_end.rescues==e.rescues && last_start==e.id;
                if (e.event==GL_EVENTS+3 || e.event==GL_EVENTS+2)
                    run.sequence=decision.sequence=0;
                /* Require one intact, consecutive, same-turn triple.
                 * Never impute a count from the surrounding packets. */
                bool complete=e.event==GL_EVENTS+7 && begin.sequence && raw.sequence &&
                    raw.sequence-begin.sequence==1 && e.sequence-raw.sequence==1 &&
                    begin.job==raw.job && raw.job==e.job &&
                    begin.turn==raw.turn && raw.turn==e.turn &&
                    begin.rescues==raw.rescues && raw.rescues==e.rescues &&
                    e.id>=begin.id && e.id-begin.id<=54;
                if (complete)
                    printf(",%u,%u,%u,%u",begin.id,e.id,raw.id,begin.verdict);
                else fputs(",,,,",stdout);
                /* A phase change is not a completed graph. Bound only the
                 * first observed increase from the motion sample, assuming
                 * monotonic raw40 within this uninterrupted job and rescue. */
                /* A queued proof can retire under an older generation.
                 * Only launch and runtime observations identify current work. */
                if (motion.sequence && ((e.event>=GL_EVENTS+5 && motion.job!=e.job) ||
                    motion.rescues!=e.rescues ||
                    e.event==GL_LAUNCH || e.event==GL_EVENTS+2 || e.event==GL_EVENTS+4 ||
                    e.event==GL_EVENTS || e.event==GL_EVENTS+3)) motion.sequence=0;
                if (at_motion) {
                    motion=e;
                    printf(",%u,,",last_value);
                } else if (complete && motion.sequence && raw.id>last_value &&
                           begin.id>=graph_end.id && last_start>=motion.id) {
                    printf(",,%u,%u",last_start-motion.id,e.id-motion.id);
                    motion.sequence=0;
                } else fputs(",,,",stdout);
                putchar(',');
                if (boundaries && complete && launch.sequence && begin.sequence-launch.sequence==1 &&
                    launch.turn==begin.turn && launch.job==begin.job &&
                    launch.rescues==begin.rescues) {
                    if (launch.event==GL_LAUNCH) fputs("job",stdout);
                    else if (launch.id==begin.id) fputs("restart",stdout);
                }
                if (e.event==GL_LAUNCH || e.event==GL_EVENTS) launch=e;
                else if (e.event!=GL_EVENTS+5 && e.event!=GL_EVENTS+6) launch.sequence=0;
                if (complete) {
                    if (raw.id<last_value || begin.id<graph_end.id) motion.sequence=0;
                    graph_end=e;
                    last_start=begin.id;
                    last_value=raw.id;
                } else if (e.event==GL_EVENTS+7) {
                    graph_end.sequence=motion.sequence=0;
                }
                if (e.event==GL_EVENTS+5) begin=e;
                else if (e.event==GL_EVENTS+6) raw=e;
                else begin.sequence=raw.sequence=0;
                putchar('\n');
            }
        }
        if (!lost && gaps!=censored) goto done;
        if (emit) fprintf(stderr,"retained=%u overwritten=%" PRIu64 " censored_reports=%" PRIu64
                          " incomplete_snapshot=%u open_decision=%u open_run=%u\n",
                          n,lost,censored,!!r.pending,!!decision.sequence,!!run.sequence);
    }
    for (unsigned i=0;i<used;i++)
        print_counts((uint32_t)session,&jobs[i],NULL,0,lost,censored);
    rc=fflush(stdout)||ferror(stdout);
done:
    free(jobs);
    free(rows);
    return rc;
}
static int trace_audit(const char *path,bool counts) {
    FILE *in=fopen(path,"rb");
    if (!in) return 1;
    int rc=replay_obs(in,counts);
    return fclose(in)!=0 || rc;
}
