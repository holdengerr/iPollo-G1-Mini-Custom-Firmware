/* A single explicit cold observation, before the fan and sensor primes.
 * Four-byte pointer then a separate four-byte read. Never clear or issue
 * a command here. No alternate address, retries or inferred completion. */
static bool mark(uint64_t prior,uint64_t cap,uint64_t *out)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0 ||
        (uint64_t)t.tv_sec>=UINT64_MAX/1000000000ull) return false;
    *out=1000000000ull*(uint64_t)t.tv_sec+(uint64_t)t.tv_nsec;
    return *out && *out>=prior && *out<cap;
}

static bool read_command(int fd,struct slot_receipt *r,uint64_t floor,uint64_t cap)
{
    const unsigned char p[4]={0x4f,0x00,0x02,0x68};
    unsigned char data[4];
    r->pointer_rc=r->read_rc=-2;
    if (!mark(floor,cap,&r->begin_ns)) return false;
    r->pointer_rc=(int)write(fd,p,sizeof p);
    r->pointer_errno=r->pointer_rc<0?errno:0;
    if (!mark(r->begin_ns,cap,&r->pointer_ns) || r->pointer_rc!=4) return false;
    r->read_rc=(int)read(fd,data,sizeof data);
    r->read_errno=r->read_rc<0?errno:0;
    if (!mark(r->pointer_ns,cap,&r->end_ns) || r->read_rc!=4) return false;
    r->marker=(uint32_t)data[0]<<24 | (uint32_t)data[1]<<16 |
              (uint32_t)data[2]<<8 | data[3];
    return !r->marker;
}

static bool command_idle(struct g1_run *r,const struct g1_inputs *i)
{
    struct guard_board *o=&r->board.origin;
    uint64_t t,seq,after;
    if (!cold(o,&t,false) || o->deadline-t<=10 || o->deadline>UINT64_MAX/1000000u)
        return false;
    uint64_t cap=t+10;
    if (!i->command_grant(o->ctx,i->epoch,o->session,o->bridge_fd,&cap) ||
        cap<=t || cap>t+10 ||
        !read_command(o->bridge_fd,&r->command,t*1000000u,cap*1000000u) ||
        !g1_issue_read(o->issues,o->issue_fd,getpid(),0,&seq) ||
        !bound_first(&r->before,o->issues) || !same_boot(r->board.boot_id) ||
        !gu_clock_ms(&after) || after<r->command.end_ns/1000000u || after>=cap)
        return false;
    r->first_issue_total=o->issues->total;
    r->cold_idle=true;
    current=r;
    source=o->observe;
    o->observe=observed;
    return true;
}

#ifdef G1_TEST_PREFLIGHT
bool check_command(int fd,uint64_t cap)
{
    struct slot_receipt r={0};
    return read_command(fd,&r,0,cap);
}
#endif
