"""Only for a temporary direct guardian with the original stop contract."""
def clamp(source):
    old = '        int n=poll(&fd,1,POLL_MS);'
    if source.count(old)!=1:
        raise ValueError('unexpected guardian poll site')
    return source.replace(old,'''        int wait=POLL_MS;
        if (g->phase!=TRIPPED) {
            uint64_t left=earlier(g->lease,g->board->deadline)-now;
            uint64_t limit=g->phase==NEW?1000:g->phase==PRIME?4000:PARENT_LEASE;
            /* The preceding checks reject expiry and backward time. */
            left=earlier(left,limit-(now-g->last_input));
            if (left<(uint64_t)wait) wait=(int)left;
        }
        int n=poll(&fd,1,wait);''')
