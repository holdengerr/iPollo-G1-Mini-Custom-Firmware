/* Exercise the difference between known absence of a send attempt and an
 * attempted write with only a prefix accepted by the local stream. */
static unsigned shorten, attempted;
ssize_t __real_send(int,const void *,size_t,int);
ssize_t __wrap_send(int fd,const void *buf,size_t n,int flags)
{
    if (shorten && fd==pool[0]) {
        assert(n>40 && !attempted);
        ++attempted;
        return __real_send(fd,buf,13,flags);
    }
    return __real_send(fd,buf,n,flags);
}

static bool expire_after_poll(void *ctx,struct tg_sample *out)
{
    if (checked && !seen++) advance((unsigned)(by-sample.frame.now));
    return observe(ctx,out);
}

static bool clean_during_launch(void *ctx,struct tg_sample *out)
{
    if (checked && !seen++) feed(pool[1],notice,notice_len);
    return observe(ctx,out);
}

static void faults(void)
{
    begin_stream();
    size_t n=fill(pool[0]);
    queue_first();
    clear_filler(pool[1],n);
    shorten=1;
    assert(!nr_once(&owner,0) && owner.fault==NR_UNCERTAIN && h.failed);
    shorten=0;
    assert(attempted==1 && h.pool.unknown==1 && h.pool.cursor==1 && !owner.stats.submits);
    char buf[GP_LINE];
    assert(read(pool[1],buf,sizeof buf)==13);
    assert(!nr_once(&owner,0));
    would_block(pool[1]);
    finish();

    begin_stream();
    n=fill(pool[0]);
    queue_first();
    hardware_empty();
    turn();
    clear_filler(pool[1],n);
    by=owner.pool_by;
    assert(by && by>sample.frame.now);
    g.evidence=expire_after_poll;
    bool ok=nr_once(&owner,0);
    assert(seen && sample.frame.now==by);
    assert(!ok && owner.fault==NR_DEADLINE && !owner.stats.submits && !h.pool.unknown);
    would_block(pool[1]);
    finish();

    begin_stream();
    launch_probe=1;
    n=fill(uout[1]);
    message(2,false,true);
    feed(pool[1],notice,notice_len);
    turn();
    assert(sch.waiting_job);
    clear_filler(uout[0],n);
    message(3,true,false);
    g.evidence=clean_during_launch;
    ok=nr_once(&owner,0);
    launch_probe=0;
    assert(seen);
    assert(!ok && owner.fault==NR_PROTOCOL && owner.stats.jobs==1);
    would_block(uout[0]);
    finish();
    puts("PASS partial send stop, deadline and superseded launch");
}

static void repeated_defer(void)
{
    begin_stream();
    queue_first();
    hardware_empty();
    turn();
    char buf[GP_LINE]={0};
    assert(read(pool[1],buf,sizeof buf-1)>0 && strstr(buf,"\"job_id\":41}"));
    assert(h.pool.pending[0].request==1000 && h.pool.cursor==1);
    message(2,false,true);
    feed(pool[1],notice,notice_len);
    turn();
    launched_next(2,false);
    uint8_t wire[GL_RESULT_SIZE],data[GL_RESULT];
    memcpy(data,proofs[1],sizeof data);
    data[180]=0x15;
    data[181]=0x61;
    set_crc(data,sizeof data);
    gl_write(wire,GL_PROOF,0,sample.session,2,2,data);
    size_t n=fill(pool[0]);
    feed(uin[1],wire,sizeof wire);
    turn();
    response(2,2,GL_ADMITTED);
    assert(h.pool.cursor==1 && pl_count(ledger)==2);
    clear_filler(pool[1],n);
    by=owner.pool_by;
    assert(by>sample.frame.now);
    for(unsigned i=0;i<2;++i) {
        checked=seen=0;
        hook=4;
        g.evidence=inject;
        turn();
        assert(checked && seen && !h.pool.pending[1].request && h.pool.pending[0].request==1000);
        assert(owner.pool_by==by && !h.pool.unknown && h.pool.cursor==1);
        assert(h.pool.next_id==1002+i && owner.stats.submits==1);
        would_block(pool[1]);
    }
    checked=seen=0;
    g.evidence=expire_after_poll;
    assert(!nr_once(&owner,0) && seen && owner.fault==NR_DEADLINE);
    assert(h.pool.unknown==1 && owner.stats.submits==1 && sample.frame.now==by);
    assert(!nr_once(&owner,0));
    would_block(pool[1]);
    finish();
    puts("PASS two deferrals, original deadline and one earlier unknown");
}
