"""Only after the full direct-trial audit. Does not change credit totals."""
from hashlib import sha256
import re

def reconcile(data,report,rows,admitted,accepted):
    def need(ok):
        if not ok:
            raise ValueError("inconsistent rescue edge")
    def numbers(line,n):
        a=line.split(b" ")
        need(len(a)==n and all(re.fullmatch(rb'0|[1-9][0-9]{0,9}',v) for v in a))
        return list(map(int,a))
    need(len(data)<=2048 and data.startswith(b"G1E1 ") and data.endswith(b"\n"))
    header,*events=data[5:-1].split(b"\n")
    session,last,count,blind=numbers(header,4)
    snap=report["mcu_snapshot"]
    need(not snap["journal_broken"] and session==report["session"])
    need(last==snap["journal_through"] and count==len(events)<=20 and blind in (0,1))
    turns=report["replacement_turns"]["launch_turns"]
    epochs={}
    prev=prior_turn=prior_job=0
    pairs=[]
    for line in events:
        seq,t,g,e,i=numbers(line,5)
        need(prev<seq<=last and prior_turn<t<=(snap["journal_event_turn"] or 0))
        need(g>=prior_job and g in turns and turns[g] is not None and turns[g]<=t)
        end=turns.get(g+1)
        need(end is None or t<end)
        need(e==epochs.get(g,0)+1 and 1<=e<=3)
        need(report["by_generation"][g]["observed_rescue_mask"] & (1<<(e-1)))
        epochs[g]=e
        prev,prior_turn,prior_job=seq,t,g
        matches=[r for r in rows if r[1]==g and r[2]==t and r[3] and r[4] and r[14]==e-1]
        need(len(matches)<=2 and i==(matches[-1][0] if matches else 0))
        if not i: continue
        need(seq>=5 and (len(matches)==1 or matches[0][0]+1==i))
        r=matches[-1]
        pairs.append(dict(job=g,turn=t,result_id=i,rescue=e,sequence=seq,
                          same_turn_enqueues=len(matches),attempts=r[6],frames=r[7],
                          terminal=r[11],eligible=(g,i) in admitted,credited=(g,i) in accepted))
    if not (blind or snap["trace_blind"]):
        for g,stats in report["by_generation"].items():
            need(stats["observed_rescue_mask"]==(1<<epochs.get(g,0))-1)
    return dict(sha256=sha256(data).hexdigest(),observed_rescues=count,
                censored=bool(blind or snap["trace_blind"]),tail_unknown=True,pairs=pairs)
