/* Called before life_report on the same ordered serial callback. */
static struct {
    struct obs_event last;
    unsigned n;
    bool frozen;
    struct rescue_edge { uint32_t seq,turn,job,epoch,id; } rows[G1_RUN_CAP];
} edge_log;

static void edge_note(const struct obs_report *rep)
{
    if (edge_log.frozen) return;
    if (rep->censor || rep->first_missing || w.h.monitor.censored ||
        w.life.blind || w.life.broken || rep->n>OBS_RUN_MAX) {
        edge_log.frozen=true;
        return;
    }
    for (unsigned i=0;i<rep->n;i++) {
        const struct obs_event *v=rep->events+i,*p=&edge_log.last;
        if (!v->sequence || v->sequence!=p->sequence+1u) {
            edge_log.frozen=true;
            return;
        }
        if (v->event==L_RESCUE) {
            if (edge_log.n>=G1_RUN_CAP) { edge_log.frozen=true; return; }
            uint32_t id=(p->event==GL_ENQUEUE && p->job==v->job &&
                p->turn==v->turn && p->rescues+1u==v->rescues)?p->id:0;
            edge_log.rows[edge_log.n++]=(struct rescue_edge){
                v->sequence,v->turn,v->job,v->rescues,id};
        }
        edge_log.last=*v;
    }
}
static bool edge_save(void)
{
    const struct lifecycle *l=&w.life;
    if (!w.session || w.session!=l->session || l->broken ||
        l->rescues!=edge_log.n || l->sequence!=edge_log.last.sequence) return false;
    int fd=openat(w.dir,"rescue-edge.v1",O_CREAT|O_EXCL|O_NOFOLLOW|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if(!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1E1 %u %u %u %u\n",w.session,l->sequence,edge_log.n,
        (unsigned)(edge_log.frozen || l->blind || w.h.monitor.censored))>0;
    for(unsigned i=0;ok && i<edge_log.n;i++){
        const struct rescue_edge *r=&edge_log.rows[i];
        ok=fprintf(f,"%u %u %u %u %u\n",r->seq,r->turn,r->job,r->epoch,r->id)>0;
    }
    ok=ok && !fflush(f) && !fsync(fd);
    return !fclose(f) && ok && !fsync(w.dir);
}
