"""Preserve the original callback stream, including two blocked checks in one turn."""
def reserve(m):
    from hashlib import sha256
    from pathlib import Path
    prior=Path(__file__).with_name("overlay.py")
    assert sha256(prior.read_text().encode()).hexdigest()=="25e972df36a14d3d558a39621e0515da18a9920e8c1d6139a214b8da5768c4fa"
    env={}
    exec(prior.read_text(),env)
    env["reserve"](m)
    journal(m)


def journal(m):
    """Apply only the queue observation change to the control."""
    def edit(file,old,new):
        p=m/file
        s=p.read_text()
        assert s.count(old)==1,old
        p.write_text(s.replace(old,new))
    edit("export.inc","enum { EXTRACT_AND_ENQUEUE=255 };",
         "enum { OFFSET_FULL=253, DOUBLE_FULL=254, EXTRACT_AND_ENQUEUE=255 };")
    edit("export.inc","    if (event==EXTRACT_AND_ENQUEUE) {","""    if (event==DOUBLE_FULL || event==OFFSET_FULL) {
        if (depth!=GL_QUEUE || delta>=id || id>256 || r->verdict) return false;
        /* Ordinary event frames only. The old wire run implies two events
         * per turn, so it cannot represent this four-event cadence. */
        *turn+=(delta+(event==OFFSET_FULL ? 2u : 0u))/4;
        event=(delta&1u) ? GL_BLOCKED : GL_OBSERVED;
        id=0;
    } else if (event==EXTRACT_AND_ENQUEUE) {""")
    edit("foreground.inc","        uint32_t span = last->id;","""        uint32_t span = last->id;
        /* A row may begin on either poll. Already visible turn and
         * sequence values cannot change when the row is promoted. */
        bool offset=last->event==OFFSET_FULL || (last->event==GL_OBSERVED && span==4);
        if ((offset || last->event==DOUBLE_FULL || (last->event==GL_OBSERVED && span==2)) &&
            last->depth==GL_QUEUE && last->job==job && last->rescues==s->watchdog_rescues &&
            span>=2 && span<256 && seq-last->sequence==span &&
            event_code==((span&1u) ? GL_BLOCKED : GL_OBSERVED) &&
            e->turn-last->turn==(span+(offset ? 2u : 0u))/4) {
            last->event=offset ? OFFSET_FULL : DOUBLE_FULL;
            last->id=span+1;
            e->sequence=seq;
            return;
        }""")
