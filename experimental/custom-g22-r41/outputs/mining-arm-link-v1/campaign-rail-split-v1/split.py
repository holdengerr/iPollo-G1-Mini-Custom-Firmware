"""Apply only to a fresh paired host source tree, including all consumers."""
from pathlib import Path
from hashlib import sha256
from shutil import copyfile

def apply(root):
    if not __debug__: raise SystemExit("enable assertions")
    src=root/'src'
    here=Path(__file__).resolve().parent
    pins={
        'thermal.c':'d06592d5c6bbb56cd20fe8b3d17dd2a3f0e1912d5db37125837c9d1bbdbc1749',
        'supervisor.c':'8ade6e6bd99085a4360b3c395b312198ec4f6b3aa124e7ddb82e1a92a1518376',
        'supervisor.h':'a2a011d24644ee3cc4efb9699d63a3c92b2090ba355556e59cb5f6d2e049add7',
        'dispatch.c':'da5a92462039832164e5eeba41eb4d8bad6a45302d9d50920ba734fe52746ab4'}
    for name,pin in pins.items():
        assert sha256((src/name).read_bytes()).hexdigest()==pin,name
    def edit(name,a,b):
        p=src/name
        s=p.read_text()
        assert s.count(a)==1,a
        p.write_text(s.replace(a,b))
    for name in ('rail_split.h','rail_split.c'):
        assert not (src/name).exists()
        copyfile(here/name,src/name)
    edit('supervisor.h','struct sv_event {','''struct sv_event {
    /* CLOCK_MONOTONIC bracket. Reservation is the original lower
     * bound in milliseconds. Both transfer stamps are nanoseconds. */
    uint64_t reservation, io_begin_ns, io_end_ns;''')
    edit('supervisor.h','    bool pending;', '''    uint64_t issued_ns, reply_done_ns;
    bool pending;''')
    edit('supervisor.c','    if(e.kind==SV_REQUEST) {\n        if(s->pending',
         '''    /* Reject a missing, reversed or future transfer bracket. */
    const uint64_t unit=1000000;
    if (!e.io_begin_ns || e.io_end_ns<e.io_begin_ns || e.io_end_ns/unit>now) return false;
    if(e.kind==SV_REQUEST) {
        if (e.reservation<s->start || e.reservation>e.io_begin_ns/unit ||
            now-e.reservation>=ALARM ||
            (s->phase==SV_POST && e.reservation<=s->arm) ||
            (s->phase!=SV_POST && s->reply &&
             (e.reservation<s->reply || e.reservation-s->reply<PAUSE ||
              e.io_begin_ns<s->reply_done_ns ||
              e.io_begin_ns-s->reply_done_ns<PAUSE*unit))) return false;
        if(s->pending''')
    edit('supervisor.c','        s->request=now;', '''        s->request=e.reservation;
        s->issued_ns=e.io_end_ns;''')
    edit('supervisor.c','    if(!s->pending || !f->mailbox_idle || now-s->request<SETTLE ||',
         '''    if(!s->pending || !f->mailbox_idle || now-s->request<SETTLE ||
       !s->issued_ns || e.io_begin_ns<s->issued_ns ||
       e.io_begin_ns-s->issued_ns<SETTLE*unit ||''')
    edit('supervisor.c','    s->reply=now;', '''    s->reply_done_ns=e.io_end_ns;
    s->reply=now;''')
    edit('thermal.c','''    if (active && e.kind==SV_REQUEST &&
        (!g->attached || !g->serial.core_active || g->serial.rail_start!=f.now))
        return halt(g);''','''    if (active && (e.kind==SV_REQUEST || e.kind==SV_REPLY)) {
        const struct dispatch *d=&g->serial;
        if (!g->attached || !d->core_active || f.now>=d->rail_limit ||
            (e.kind==SV_REQUEST && (d->rail_start!=e.reservation || f.now>=d->rail_by)) ||
            (e.kind==SV_REPLY && d->rail_start!=s->request))
            return halt(g);
    }''')
