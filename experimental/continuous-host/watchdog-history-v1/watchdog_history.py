"""Direct G22 only, with 0x20000 low polls per progress sample."""
def history(report, rows):
    if not report["continuity_observed_prefix"]:
        return None
    interval=0x20000
    required=6*interval
    pairs=[]
    last=None
    for row in rows:
        if not row[3]:
            continue
        pid,job,turn=row[:3]
        epoch=row[14]
        if last and last[1]==job:
            previous,_,start,before=last
            delta=turn-start
            rescues=epoch-before
            if delta<0 or rescues<0:
                raise ValueError("unordered watchdog observations")
            if rescues:
                # At most one ready_once per turn. The later extraction
                # precedes that poll or requires READY high on it.
                prior=max(0,rescues*required-delta)
                if prior>=required:
                    raise ValueError("more restarts than the turn span permits")
                pairs.append(dict(capture_job=job,previous_id=previous,result_id=pid,
                    turns=delta,restarts=rescues,prior_low_polls_min=prior,
                    prior_equal_samples_min=prior//interval))
        last=(pid,job,turn,epoch)
    return pairs
