"""Bound graph transitions around native replacement writes, never ASIC starts.
Intervals assume a monotone counter with no hidden reset. Times in Linux ms.
"""
import csv
import json
import sys
from pathlib import Path

def analyze(root):
    meta, = root.glob("tuned-*.json")
    m = json.loads(meta.read_text())
    with meta.with_suffix(".events").open() as stream:
        rows = list(csv.DictReader(stream))
    assert all(int(r["session"]) == m["session"] and int(r["sequence"]) == i
               for i,r in enumerate(rows,1))
    assert rows[-1]["event"] == "end_dropped_rows" and int(rows[-1]["value"]) == 0
    pid, = {int(r.split()[0]) for r in (root/"graphs").read_text().splitlines()}
    samples = []
    for row in (root/"phase").read_text().splitlines():
        kind,*v = row.split()
        assert int(v[0]) == pid
        if kind in ("late","busy"):
            continue
        assert kind == "sample"
        _,_,a,t,g,p,_,u,b = map(int,v)
        assert 0 <= b-a <= 20 and t <= u
        assert m["first_dispatch_ns"] <= a*1000000 and b*1000000 <= m["end_ns"]
        if samples:
            assert samples[-1][1] <= a and samples[-1][2] <= g and samples[-1][3] < t
        samples.append((a,b+1,g,u))
    def ms(r):
        return int(r["monotonic_ns"])/1e6
    jobs = {r["assignment"]:r for r in rows if r["event"] in ("clean_job","job")}
    policy = {r["assignment"]:int(r["value"]) for r in rows if r["event"]=="pool_policy"}
    dispatch = [r for r in rows if r["event"]=="dispatch"]
    assert len(dispatch)==m["jobs"] and (not policy or jobs.keys()==policy.keys())
    print(root.name, "session",m["session"],"jobs",len(dispatch))
    valid = 0
    for i,r in enumerate(dispatch):
        key=r["assignment"]
        at=ms(r)
        job=jobs[key]
        info=policy.get(key)
        flags="unobserved"
        if info is not None:
            flags=("explicit_true" if info&2 else "explicit_false" if info&1 else "absent")
            flags+=f" height={info>>32} mask={info&255}"
        print("generation",r["generation"],job["event"],flags,"host_ms",round(at-ms(job),3),end=" ")
        if not i:
            print("initial")
            continue
        j=next((k for k,s in enumerate(samples) if s[0]>at),len(samples))
        if not 0<j<len(samples) or samples[j-1][1]>at or samples[j-1][2]!=samples[j][2]:
            print("unresolved boundary")
            continue
        g=samples[j][2]
        start=end=j
        while start and samples[start-1][2]==g:
            start-=1
        while end+1<len(samples) and samples[end+1][2]==g:
            end+=1
        if (not start or end+1>=len(samples) or samples[start-1][2]!=g-1 or
            samples[end+1][2]!=g+1 or
            any(samples[k+1][0]-samples[k][0]>300 for k in range(start-1,end+1)) or
            (i+1<len(dispatch) and ms(dispatch[i+1])<=samples[end+1][1]) or
            ms(dispatch[i-1])>=samples[start-1][0]):
            print("unresolved neighbors")
            continue
        valid+=1
        print("graph",g,"prior_ms",int(at-samples[start][1]),int(at-samples[start-1][0])+1,
              "next_ms",int(samples[end][0]-at),int(samples[end+1][1]-at)+1)
    print("resolved",valid,"of",len(dispatch)-1)

if __name__=="__main__":
    for path in sys.argv[1:]:
        analyze(Path(path))
