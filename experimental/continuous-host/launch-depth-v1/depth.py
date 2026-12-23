"""Supplemental post-clear occupancy using only the verified lifecycle prefix."""
import re
from hashlib import sha256


def reconcile(data, report, results):
    def need(ok):
        if not ok:
            raise ValueError("inconsistent launch occupancy")

    snap = report["mcu_snapshot"]
    turns = report["replacement_turns"]["launch_turns"]
    seen = sum(t is not None for t in turns.values())
    need(not snap["journal_broken"] and 0 < seen <= len(turns) <= 240)
    need(len(data) <= 16384 and data.endswith(b"\n"))
    header, *lines = data[:-1].split(b"\n")
    prefix = f'G1LD1 {report["session"]} {seen} '.encode()
    need(header in (prefix+b"0",prefix+b"1") and len(lines)==seen)
    prior=0
    samples={}
    for job,line in enumerate(lines,1):
        parts=line.split(b" ")
        need(len(parts)==5 and all(re.fullmatch(rb"0|[1-9][0-9]{0,9}",p) for p in parts))
        j,seq,t,depth,unsent=map(int,parts)
        need(j==job and prior<seq<=snap["journal_through"] and turns[j]==t)
        prior=seq
        # Enclosing result rows can place ACKs either side of a launch
        # in its turn. A clear tied to this launch always precedes it.
        lower=upper=waiting=sent_clear=unsent_clear=0
        for r in results:
            if not r[4] or r[1]>=j:
                continue
            end,terminal,replaced=r[10],r[11],r[13]
            if replaced==j:
                need(end==t and terminal in (8,9))
                sent_clear+=terminal==9
                unsent_clear+=terminal==8
                continue
            if terminal and end<t:
                continue
            upper+=1
            lower+=not (terminal==10 and end==t)
            waiting+=not r[6] or r[5]>t
        need(lower<=depth<=upper and waiting==unsent<=depth)
        need(depth+sent_clear+unsent_clear<=4)
        samples[j]=dict(sequence=seq,turn=t,retained=depth,retained_unsent=unsent,
                        cleared_sent=sent_clear,cleared_unsent=unsent_clear,
                        before_clear=depth+sent_clear+unsent_clear)
    return dict(sha256=sha256(data).hexdigest(),samples=samples,
                unknown_launches=[j for j,t in turns.items() if t is None],
                censored=header.endswith(b"1") or snap["trace_blind"])
