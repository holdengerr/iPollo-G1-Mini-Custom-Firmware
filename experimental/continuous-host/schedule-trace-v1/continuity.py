"""Classify pairs after the caller has verified the lifecycle and credit ledgers."""


def need(ok):
    if not ok:
        raise ValueError("inconsistent extraction history")


def credit_index(fields):
    """Only for the same bytes already checked by the pinned credit scorer."""
    admitted=set()
    accepted=set()
    for f in fields:
        if f[0]=="L":
            key=int(f[2]),int(f[5])
            if f[7:9]==["1","1"]:
                admitted.add(key)
        elif f[0]=="S" and f[6]=="3":
            need(key in admitted)
            accepted.add(key)
    return admitted,accepted


def annotate(report,rows,admitted,accepted):
    # Gaps stop lifecycle joining. Preserve all original totals but withhold
    # the stronger comparison when any of the observation checks failed.
    clean=not any(report[k] for k in ("trace_blind","lost_packets","lost_events",
        "event_holes","unmatched","missing_frames","extra_frames",
        "partial_pages","unverified_snapshots"))
    report["continuity_observed_prefix"]=clean
    groups=report["by_generation"]
    need(len(accepted)==report["accepted"] and len(admitted)==report["eligible_rows"])
    need(accepted<=admitted and admitted<={(r[1],r[0]) for r in rows if r[7]})
    previous_id=last_job=last_turn=last_epoch=last_extracted=0
    candidates={g:[] for g in groups}
    for r in rows:
        i,g,t,extracted,enqueued,first,attempts,frames,writes,ack,end,terminal,verdict,_,epoch=r
        need(0<g<=20 and g in groups and previous_id<i<=1024 and 0<=epoch<=3)
        previous_id=i
        if not extracted:
            need(not (epoch or t or first or attempts or enqueued or terminal or end or verdict))
            continue
        need(i==last_extracted+1 and g>=last_job and last_turn<=t<=0xffffffff)
        need(epoch<=groups[g]["rescue_runs_lower_bound"] and (g>last_job or epoch>=last_epoch))
        need(groups[g]["observed_rescue_mask"] & ((1<<epoch)-1)==(1<<epoch)-1)
        last_extracted,last_job,last_turn,last_epoch=i,g,t,epoch
        need((not attempts and not first) or (attempts and enqueued and t<=first<=0xffffffff))
        need((not terminal and not end) or (terminal and enqueued and max(t,first)<=end<=0xffffffff))
        need((terminal!=10 and not verdict) or (terminal==10 and attempts and 1<=verdict<=4))
        if terminal==10 and clean:
            need(attempts==frames and writes and ack==verdict)
        candidates[g].append(r)
    for g,stats in groups.items():
        stats["continuity"]=None
        if not clean:
            continue
        # A different counter establishes a restart between the two
        # extractions. It does not locate it relative to retirement.
        anchors=[]
        counts=dict(prior_admitted_retirement=0,tied_anchors=0,changed_since_anchor_extraction=0,
                    same_epoch=0,eligible_later=0,accepted_later=0,both_accepted=0)
        for r in candidates[g]:
            key=g,r[0]
            eligible=[a for a in anchors if a[10]<r[2]]
            if eligible:
                counts["prior_admitted_retirement"]+=1
                latest=max(a[10] for a in eligible)
                tied=[a for a in eligible if a[10]==latest]
                a=tied[0]
                if len(tied)>1:
                    counts["tied_anchors"]+=1
                elif a[14]!=r[14]:
                    counts["changed_since_anchor_extraction"]+=1
                else:
                    counts["same_epoch"]+=1
                    counts["eligible_later"]+=int(key in admitted)
                    counts["accepted_later"]+=int(key in accepted)
                    counts["both_accepted"]+=int(key in accepted and (g,a[0]) in accepted)
            if r[11]==10 and r[9]==r[12]==1 and key in admitted:
                anchors.append(r)
        stats["continuity"]=counts
