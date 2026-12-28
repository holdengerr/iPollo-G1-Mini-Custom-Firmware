/* One process per session, bounded memory. Record only work writes, never
 * connection or login traffic. A full write does not establish ASIC launch. */
enum { WORK_ROWS=256, WORK_BYTES=278 };
static struct work_record {
    uint64_t ns,assignment;
    uint32_t generation;
    int result;
    unsigned length;
    unsigned char wire[WORK_BYTES];
} work_rows[WORK_ROWS];
static unsigned work_count;
static bool work_overflow;
void work_capture(uint64_t ns,uint32_t generation,uint64_t assignment,
                  const void *wire,unsigned length,int result) {
    if (!ns || !generation || !assignment || !wire ||
        (length!=260 && length!=278) || work_count>=WORK_ROWS) {
        work_overflow=true;
        return;
    }
    struct work_record *r=&work_rows[work_count++];
    r->ns=ns;
    r->generation=generation;
    r->assignment=assignment;
    r->length=length;
    r->result=result;
    memcpy(r->wire,wire,length);
}
static bool work_export(const char *ledger_path,uint32_t session_id) {
    char path[512];
    if (!ledger_path || !session_id) return false;
    int n=snprintf(path,sizeof path,"%s.work",ledger_path);
    if (n<=0 || (size_t)n>=sizeof path) return false;
    int fd=open(path,O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_EXCL|O_CREAT,0600);
    if (fd<0) return false;
    FILE *f=fdopen(fd,"w");
    if (!f) { close(fd); return false; }
    bool ok=fprintf(f,"G1WORK1 session=%u rows=%u overflow=%u\n",
                    session_id,work_count,(unsigned)work_overflow)>0;
    for (unsigned i=0;ok && i<work_count;i++) {
        const struct work_record *r=&work_rows[i];
        char hex[2*WORK_BYTES+1];
        for (unsigned j=0;j<r->length;j++) {
            static const char digits[]="0123456789abcdef";
            hex[2*j]=digits[r->wire[j]>>4];
            hex[2*j+1]=digits[r->wire[j]&15];
        }
        hex[2*r->length]=0;
        ok=fprintf(f,"%"PRIu64" %u %"PRIu64" %d %s\n",
                   r->ns,r->generation,r->assignment,r->result,hex)>0;
    }
    ok=ok && fputs("END\n",f)>=0 && !fflush(f) && !fsync(fd);
    return !fclose(f) && ok && !work_overflow;
}
