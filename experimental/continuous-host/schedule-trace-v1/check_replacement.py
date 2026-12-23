"""Offline registration boundaries. No proof or trial credit."""
from replacement import launch_turns, timeline, status_gaps, MASK

if not __debug__:
    raise SystemExit("Keep assertions enabled")


def check(rows,events,entry=29200,why=2,end=31000,owner=60000):
    base=(1<<32)-200
    assignments=[(i,h,(base+t+30000)&MASK) for i,(t,h) in enumerate(rows,1)]
    jobs={g:dict(assignment=a,issue_ms=base+t,first_started_observation_ms=base+s)
          for g,(a,t,s) in enumerate(events,1)}
    return timeline(assignments,jobs,base,base+entry,base+entry+300,why,base+end,base+owner)


def refuse(*args):
    try:
        check(*args)
    except ValueError:
        return
    raise AssertionError("accepted impossible order")


single=[(100,1)]
initial=[(1,100,110)]
later=single+[(1000,2)]
sample=check(later+[(1000,3),(29100,4)],[(1,100,1500),(3,1500,1600)],29200,1,31000,31000)
assert sample["never_issued"]==2
assert sample["higher_height_replacements"]==[dict(old_generation=1,new_generation=2,
    newer_registrations_before_issue=1,registration_to_issue_upper_ms=501,
    registration_to_confirmation_upper_ms=601)]
assert sample["unreplaced_height_advance"]["relation_to_drain"]=="before"
assert check(single+[(28300,2)],initial,28300,2,30100)["full_gaps_at_least_28200ms"]==1
assert check(single+[(28400,2)],initial,28300,2,30100)["registrations_after_drain"]==1
assert check(later,[(1,1000,1000),(2,1000,1001)],29200)["never_issued"]==0
assert not check(single,initial+[(1,12100,12200)],28300,2,30100)["higher_height_replacements"]
assert check(single,initial,2000,3,3800)["drain_reason"]==3
assert check(single,initial,9000,1,10000,10000)["drain_reason"]==1
refuse(later,initial+[(1,12100,12110)],29200)
refuse(later+[(999,3)],initial,29200)
refuse([(-1,1)],initial,28200,2,29999)
refuse(later+[(29501,3)],initial,29200)
refuse(later,initial+[(2,999,1000)],29200)
refuse(single,initial+[(1,28300,28301)],28300,2,30100)
refuse(single,[(1,8900,8910)],9000,1,10000,10000)
refuse(single+[(30000,2)],initial,30000,1,31800,31800)
refuse(single,initial,2000,3,3799)
refuse(later,initial,29200,2,30999)
refuse(later,initial,30000,1,31800,31800)
jobs={1:dict(issue_ms=400,first_started_observation_ms=451),
      2:dict(issue_ms=16400,first_started_observation_ms=20451)}
assert status_gaps(jobs,1,[450,16425],17500)["successive_gaps_ms"]==[15975]
jobs[2]["issue_ms"]=17500
assert status_gaps(jobs,1,[450,20449],20452)["minimum_interstatus_margin_ms"]==1
for invalid in ([450,20450],[399,18425],[452,18425],[450]):
    try:
        status_gaps(jobs,1,invalid,20452)
    except ValueError:
        continue
    raise AssertionError("accepted missing, expired or misplaced launch status")
for issue,status,enter in ((16400,19400,20000),(16400,16425,36425)):
    jobs[2]["issue_ms"]=issue
    try:
        status_gaps(jobs,1,[450,status],enter)
    except ValueError:
        continue
    raise AssertionError("launch or final status lapse")
print("Registration, replacement, rollover, status and drain checks passed")


# Exact endpoint ties do not provide order within a millisecond.
a={1:dict(issue_ms=100,first_started_observation_ms=110),
   2:dict(issue_ms=16100,first_started_observation_ms=16110,refresh=True)}
q=[[1,2,100,110,111,112],[2,3,200,500,501,502],
   [3,4,1900000,16000,16001,16002],[4,5,1950000,16110,16111,16112],
   [5,6,2000000,16200,16201,16202]]
r=launch_turns(a,q)[0]
assert r["minimum_turns"]==1899800 and r["maximum_turns"]==2000000
assert r["guaranteed_spare_turns_without_ack"]==97152
assert launch_turns(a,q[:-1])[0]["maximum_turns"] is None
q[2][2],q[3][2],q[4][2]=2097352,2100000,2200000
assert launch_turns(a,q)[0]["reaches_limit_without_ack"]
print("Launch turn intervals, open tail and no-ACK limit passed")
