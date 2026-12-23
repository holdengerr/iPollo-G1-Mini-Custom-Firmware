"""Small offline checks. Neither credit samples nor trial receipts."""
from continuity import annotate, credit_index

if not __debug__:
    raise SystemExit("Keep assertions enabled")


def row(i,t,epoch=0,g=1):
    return [i,g,t,1,1,t+1,1,1,1,1,t+2,10,1,0,epoch]


def classify(rows,blind=False):
    groups={r[1]:dict(rescue_runs_lower_bound=1,observed_rescue_mask=1) for r in rows}
    keys={(r[1],r[0]) for r in rows}
    report=dict(trace_blind=blind,lost_packets=0,lost_events=0,event_holes=0,
        unmatched=0,missing_frames=0,extra_frames=0,partial_pages=0,unverified_snapshots=0,
        by_generation=groups,accepted=len(keys),eligible_rows=len(keys))
    annotate(report,rows,keys,keys)
    return [v["continuity"] for v in groups.values()]


a,b,c=row(1,10),row(2,20),row(3,30,1)
stats=classify([a,b,c])[0]
assert stats["both_accepted"]==stats["same_epoch"]==stats["accepted_later"]==1
assert stats["prior_admitted_retirement"]==2 and stats["changed_since_anchor_extraction"]==1
assert classify([a,b],True)==[None]
assert classify([a,row(2,12)])[0]["prior_admitted_retirement"]==0
assert classify([a,row(2,30,0,2)])[1]["prior_admitted_retirement"]==0
lag=a.copy()
lag[10]=b[10]
assert classify([lag,b,c])[0]["tied_anchors"]==1
assert classify([lag,b,c])[0]["same_epoch"]==0
for i,v in [(9,0),(10,9),(14,2)]:
    wrong=a.copy()
    wrong[i]=v
    try:
        classify([wrong,b])
    except ValueError:
        continue
    raise AssertionError("invalid ACK, chronology or rescue accepted")
assert credit_index([r.split() for r in ["L 0 1 1 2 4 1 1 1","S 0 1000 0 0 0 3",
                                          "L 1 1 1 2 5 1 1 4","L 2 2 1 2 6 1 2 1"]])==({(1,4)},{(1,4)})
print("Epoch, retirement, generation, gap, ties and credit mapping passed")
