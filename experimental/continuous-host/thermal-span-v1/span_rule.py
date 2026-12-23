"""For the G22 thermal_span sender only."""
def apply(source):
    old="sent-sampled>=1024"
    if source.count(old)!=1:
        raise ValueError("receiver changed")
    return source.replace(old,"sent-sampled>1024u-(unsigned)r->size-1u")

def guard(join):
    def checked(frames,queries,reads,issue_ns):
        frames,queries=list(frames),list(queries)
        tagged={q[1] for q in queries}
        for seq,sample,sent,_,_ in frames:
            if sent-sample>1024-(28 if seq in tagged else 24)-1:
                raise ValueError("temperature grant exceeded sample lease")
        return join(frames,queries,reads,issue_ns)
    return checked
