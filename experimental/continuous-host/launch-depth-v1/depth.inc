/* Capture post-clear occupancy from the existing ordered MCU event.
 * record precedes life_report. Do not infer depth from the previous report. */
static struct {
    uint32_t count;
    bool frozen;
    struct launch_sample { uint32_t sequence, turn, depth, unsent; } rows[LIFE_JOBS];
} launch_depth;

static void depth_note(const struct obs_report *rep)
{
    if (launch_depth.frozen) return;
    if (rep->censor || rep->first_missing || w.h.monitor.censored ||
        w.life.blind || w.life.broken || rep->n>OBS_RUN_MAX) {
        launch_depth.frozen=true;
        return;
    }
    int64_t unsent=(int64_t)w.life.counts[GL_ENQUEUE]-w.life.counts[GL_FIRST]
                   -w.life.counts[GL_CLEAR_UNSENT];
    for (unsigned i=0;i<rep->n;i++) {
        const struct obs_event *v=&rep->events[i];
        if (v->event==GL_ENQUEUE) ++unsent;
        if (v->event==GL_FIRST || v->event==GL_CLEAR_UNSENT) --unsent;
        if (v->event!=GL_LAUNCH) continue;
        if (launch_depth.count>=LIFE_JOBS || v->job!=launch_depth.count+1 ||
            !v->sequence || unsent<0 || unsent>v->depth || v->depth>GL_QUEUE) {
            launch_depth.frozen=true;
            return;
        }
        launch_depth.rows[launch_depth.count++]=(struct launch_sample){
            v->sequence,v->turn,v->depth,(uint32_t)unsent};
    }
}

static bool depth_save(void)
{
    const struct lifecycle *l=&w.life;
    if (!w.session || l->session!=w.session || l->broken || !l->current ||
        l->current!=launch_depth.count || l->current>w.h.serial.last_started) return false;
    uint32_t prior=0;
    for (unsigned j=1;j<=l->current;j++) {
        const struct launch_sample *s=launch_depth.rows+j-1;
        if (!l->jobs[j].confirmed || l->jobs[j].run_turn!=s->turn ||
            s->sequence<=prior || s->sequence>l->sequence) return false;
        prior=s->sequence;
    }
    int fd=openat(w.dir,"launch-depth.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if (!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1LD1 %u %u %u\n",w.session,l->current,
        (unsigned)(launch_depth.frozen || l->blind || w.h.monitor.censored))>0;
    for (unsigned j=1;ok && j<=l->current;j++) {
        const struct launch_sample *s=launch_depth.rows+j-1;
        ok=fprintf(f,"%u %u %u %u %u\n",j,s->sequence,s->turn,s->depth,s->unsent)>0;
    }
    ok=ok && !fflush(f) && !fsync(fd);
    return !fclose(f) && ok && !fsync(w.dir);
}
