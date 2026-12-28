"""Post-stop replacement latency on one validated trial and connection."""
MASK=(1<<32)-1
VALID=30000
RESERVE=1800


def need(ok):
    if not ok:
        raise ValueError("inconsistent registration or issue order")


def timeline(assignments,jobs,begin,enter,quiet,why,cutoff,until):
    """A rows are (assignment, height, absolute 32-bit expiration).

    jobs maps each generation to the validated dispatch report. Timestamps
    are floored host monotonic milliseconds, including those after rollover.
    """
    need(0<begin<=enter<=quiet<cutoff<=until and until-begin<=60000)
    need(why in (1,2,3) and 0<cutoff-enter<=RESERVE)
    need(1<=len(assignments)<=64 and 1<=len(jobs)<=20)
    notices={}
    paired=set()
    last,level=begin,0
    for expected,(a,h,due) in enumerate(assignments,1):
        need(a==expected and 0<h<=MASK and h>=level and 0<=due<=MASK)
        # sc_line sets end_ms once per newly queued assignment.
        at=begin+((due-VALID-begin)&MASK)
        need(last<=at<=quiet)
        notices[a]=(at,h)
        last,level=at,h
    # sc_line runs the drain check before installing an assignment.
    # A registration at entry can precede or follow that decision.
    active=[]
    for a,(t,_) in notices.items():
        prev_due=notices[a-1][0]+VALID if a>1 else until
        if t>enter or t+RESERVE>=min(prev_due,until):
            break
        if a<len(notices) and notices[a+1][0]<enter:
            continue
        target=min(t+VALID,until)
        if why==3:
            if cutoff!=min(target,enter+RESERVE):
                continue
        elif cutoff!=target or (why==2)!=(target<until):
            continue
        active.append(a)
    need(bool(active))
    previous=0
    seen=begin
    changes=[]
    for g in range(1,len(jobs)+1):
        need(g in jobs)
        job=jobs[g]
        a=job["assignment"]
        issue=job["issue_ms"]
        need(a in notices and previous<=a<=max(active) and seen<=issue<=enter)
        need(issue+RESERVE<until)
        at,h=notices[a]
        need(at<=issue<at+VALID-RESERVE)
        if a<len(notices):
            # The next registration can be in the same millisecond.
            need(issue<=notices[a+1][0])
        seen=job["first_started_observation_ms"]
        need(issue<=seen<=quiet)
        if previous and h>notices[previous][1]:
            next_id=next(n for n in range(previous+1,a+1) if notices[n][1]>notices[previous][1])
            higher=notices[next_id][0]
            changes.append(dict(old_generation=g-1,new_generation=g,
                newer_registrations_before_issue=a-next_id,
                registration_to_issue_upper_ms=issue-higher+1,
                registration_to_confirmation_upper_ms=seen-higher+1))
        paired.add(a)
        previous=a
    unseen=[a for a in notices if a>previous and notices[a][1]>notices[previous][1]]
    tail=None
    if unseen:
        at=notices[unseen[0]][0]
        tail=dict(old_generation=len(jobs),registration_to_quiet_upper_ms=quiet-at+1,
                  relation_to_drain="before" if at<enter else "after" if at>enter else "same_ms")
    return dict(registrations=len(notices),never_issued=len(notices)-len(paired),
                registrations_after_drain=sum(t>enter for t,h in notices.values()),
                full_gaps_at_least_28200ms=sum(notices[a+1][0]-notices[a][0]>=VALID-RESERVE
                                               for a in range(1,len(notices))),
                higher_height_replacements=changes,unreplaced_height_advance=tail,drain_reason=why)


def status_gaps(jobs,initial,stamps,enter):
    """Serial launch status renews a separate timer before STARTED."""
    need(0<initial and 0<len(stamps)==len(jobs)<=20)
    prev=initial
    gaps=[]
    for g,t in enumerate(stamps,1):
        job=jobs[g]
        need(prev<=job["issue_ms"]<=t<=job["first_started_observation_ms"])
        # The supervisor launch deadline applies before the later
        # host observation of STARTED.
        need(t-prev<20000 and t-job["issue_ms"]<3000)
        gaps.append(t-prev)
        prev=t
    # The last launch may complete in drain. At least one tick must
    # succeed after entry. A final poll can finish after that tick.
    need(jobs[len(jobs)]["issue_ms"]<=enter and enter-prev<20000)
    return dict(status_ms=stamps,initial_to_first_ms=gaps[0],
                successive_gaps_ms=gaps[1:],minimum_interstatus_margin_ms=20000-max(gaps))


def launch_turns(jobs,queries):
    """Enclose fresh commits using authenticated, ordered Q rows only."""
    limit=2097152
    bounds=[]
    for g in range(1,len(jobs)+1):
        job=jobs[g]
        # A status can precede commit. Use the observation of STARTED.
        lo=max((q[2] for q in queries if q[5]<job["issue_ms"]),default=0)
        hi=min((q[2] for q in queries if q[3]>job["first_started_observation_ms"]),default=None)
        need(hi is None or hi>=lo)
        bounds.append((lo,hi))
    result=[]
    for g,((left,right),(next_left,next_right)) in enumerate(zip(bounds,bounds[1:]),1):
        low=max(0,next_left-right) if right is not None else 0
        high=next_right-left if next_right is not None else None
        need(high is None or high>=low)
        # Ignore all matching ACK renewals for this counterfactual.
        result.append(dict(previous_generation=g,generation=g+1,
            refresh=jobs[g+1]["refresh"],minimum_turns=low,maximum_turns=high,
            guaranteed_spare_turns_without_ack=limit-high if high is not None and high<limit else None,
            reaches_limit_without_ack=low>=limit))
    return result
