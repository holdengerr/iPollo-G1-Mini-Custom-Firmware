"""Only for the direct G22 with six samples of 131072 low polls."""
def opportunities(report):
    if not report["continuity_observed_prefix"]:
        return None
    turns=report["replacement_turns"]["launch_turns"]
    jobs=report["by_generation"]
    if set(turns)!=set(jobs):
        raise ValueError("launch coverage mismatch")
    intervals=[]
    for g in sorted(turns):
        start,stop=turns[g],turns.get(g+1)
        if start is None or stop is None:
            continue
        span=stop-start
        # On a successful replacement turn ready_once sees the new job.
        # A pre-replacement capture does not advance the old watchdog.
        cap=min(3,span//(6*131072))
        observed=jobs[g]["rescue_runs_lower_bound"]
        if span<=0 or observed>cap:
            raise ValueError("recovery count incompatible with foreground turns")
        intervals.append(dict(job=g,turns=span,next_is_refresh=jobs[g+1]["refresh"],
                              observed_min=observed,possible_max=cap))
    return intervals
