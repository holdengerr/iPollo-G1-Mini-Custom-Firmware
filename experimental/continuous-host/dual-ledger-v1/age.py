"""Diagnostic on already validated v2 credit bytes, ledger and schedule."""
MASK=(1<<32)-1

def need(ok):
    if not ok:
        raise ValueError("inconsistent submission timeline")

def ages(credit,ledger,jobs):
    need(ledger[:8]==b"G1PL0002")
    rows=[]
    for line in credit.decode("ascii").splitlines():
        f=line.split()
        if f[0]=="L":
            index,g,_,assignment,pid=map(int,f[1:6])
            due=int(f[9])
            observed=ledger[24+512*index+507]
            need(1<=g<=observed and observed in jobs and g in jobs)
            job=jobs[g]
            issue=job["issue_ms"]
            registered=issue-job["assignment_age_at_issue_ms"]
            expiry=registered+30000
            need(assignment==job["assignment"] and (expiry&MASK)==due)
            need(registered<=issue<=jobs[observed]["issue_ms"])
        elif f[0]=="S":
            seq,_,pending,send,reply,state=map(int,f[1:7])
            bound=send-((send-pending)&MASK)
            seen=jobs[observed]["first_started_observation_ms"]
            need(seq==index and jobs[observed]["issue_ms"]<=seen<=bound<=send<=reply and send<expiry)
            need(reply-bound<800)
            rows.append(dict(proof_id=pid,origin=g,observed=observed,assignment=assignment,
                outcome={3:"accepted",4:"rejected",5:"stale"}[state],
                registration_to_issue_ms=issue-registered,issue_to_binding_ms=bound-issue,
                observed_start_to_binding_ms=bound-seen,binding_to_send_check_ms=send-bound,registration_to_send_check_ms=send-registered,
                send_check_to_reply_ms=reply-send,remaining_at_send_check_ms=expiry-send,
                remaining_at_reply_ms=expiry-reply))
    return rows
