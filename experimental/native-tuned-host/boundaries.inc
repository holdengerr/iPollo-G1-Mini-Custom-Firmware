/* One foreground producer. No serialization, syscalls or storage on
 * the ACK fast path. Missing trailer or lost rows invalidate coverage. */
struct boundary {
    const char *name;
    uint64_t ns,assignment,value;
    uint32_t job,proof,request;
};
static struct boundary log_rows[4096];
static unsigned rows,lost_rows;
static void mark(const char *name,uint64_t t,uint32_t job,uint64_t assignment,
                 uint32_t proof,uint32_t request,uint64_t value) {
    if(rows==sizeof log_rows/sizeof *log_rows) { lost_rows++; return; }
    log_rows[rows++]=(struct boundary){name,t,assignment,value,job,proof,request};
}
static void parser_changes(uint64_t t) {
    static uint64_t crc,discard,partial;
    if(crc!=rx.crc_bad) mark("crc_bad",t,0,0,0,0,crc=rx.crc_bad);
    if(discard!=rx.discarded) mark("discarded_bytes",t,0,0,0,0,discard=rx.discarded);
    if(partial!=rx.partial) mark("partial_recovery",t,0,0,0,0,partial=rx.partial);
}
static bool export_events(const char *path,uint64_t end) {
    char file[192];
    snprintf(file,sizeof file,"%s.events",path);
    FILE *f=fopen(file,"wex");
    if(!f) return false;
    if(fputs("session,sequence,monotonic_ns,event,generation,assignment,proof,request,value\n",f)<0) goto bad;
    for(unsigned i=0;i<rows;i++) {
        const struct boundary *b=&log_rows[i];
        if(fprintf(f,"%u,%u,%"PRIu64",%s,%u,%"PRIu64",%u,%u,%"PRIu64"\n",
           session,i+1,b->ns,b->name,b->job,b->assignment,b->proof,b->request,b->value)<0) goto bad;
    }
    if(fprintf(f,"%u,%u,%"PRIu64",end_dropped_rows,0,0,0,0,%u\n",
               session,rows+1,end,lost_rows)<0 || fflush(f) || fsync(fileno(f))) goto bad;
    return !fclose(f);
bad:
    fclose(f);
    return false;
}
