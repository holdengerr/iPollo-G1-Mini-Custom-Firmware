"""Pair sequential governor and graph reads from the same slow probe.
A positive countdown change is an observed reload indicator. Flat counts
cannot diagnose idle time, reset cause, or recovery success.
"""
import csv
import json
import sys
from collections import Counter
from pathlib import Path

def summarize(root):
    meta, = root.glob('tuned-*.json')
    m = json.loads(meta.read_text())
    with meta.with_suffix('.events').open() as f:
        events = list(csv.DictReader(f))
    assert all(int(e['session']) == m['session'] and int(e['sequence']) == i
               for i,e in enumerate(events,1))
    assert events[-1]['event']=='end_dropped_rows' and not int(events[-1]['value'])
    jobs=[int(e['monotonic_ns'])/1e6 for e in events if e['event']=='dispatch']
    assert len(jobs)==m['jobs']
    obs=[line.split() for line in (root/'observations').read_text().splitlines()
         if ' active ' in line]
    graphs=[list(map(int,line.split())) for line in (root/'graphs').read_text().splitlines()]
    assert len(obs)==len(graphs) and len({g[0] for g in graphs})==1
    path=root/'recoveries'
    recoveries=None
    if path.exists():
        recoveries=[list(map(int,line.split())) for line in path.read_text().splitlines()]
        assert len(recoveries)==len(graphs)
        for g,(pid,start,total,recent,confirm,end) in zip(graphs,recoveries):
            assert (g[0],g[1],g[7])==(pid,start,end)
            assert all(0<=n<=0xffffffff for n in (total,recent,confirm))
    prev=None
    totals=Counter()
    intervals={}
    for i,(o,(_,a,t,g,window,p,u,b)) in enumerate(zip(obs,graphs)):
        tick,gov=int(o[6]),int(o[10])
        assert 0<=t-tick<=20 and len(o)==11 and 0<=b-a<=20 and t<=u
        if prev:
            A,T,G,P,U,B,V=prev
            if not (0<a-A<=1500 and U<t and abs(t-T-(a-A))<=50 and
                    G<=g and jobs[0]<=A and b<=m['end_ns']/1e6):
                totals['gap']+=1
            else:
                dispatch=any(A-20<=j<=b+1 for j in jobs)
                rise=gov>V
                flat=g==G
                key='dispatch' if dispatch else 'rise' if rise else 'other'
                totals[key]+=1
                totals[key+'_flat']+=flat
                if recoveries is not None:
                    _,_,x,y,z,_=recoveries[i-1]
                    _,_,X,Y,Z,_=recoveries[i]
                    # A recent count is one byte. Keep the complete raw
                    # word in the original export and show neighboring bits.
                    if x!=z or X!=Z or X<x:
                        totals['ambiguous']+=1
                        print(root.name,'mixed/reset at',a,x,z,X,Z)
                    else:
                        totals['covered_ms']+=a-A
                        totals['total_delta']+=X-x
                        kinds=set()
                        if dispatch:
                            kinds.add('dispatch')
                        if rise:
                            kinds.add('reload')
                        elif X>x:
                            kinds.add('watchdog')
                        intervals[i]=(kinds,g-G,(a+b-A-B)/2)
                        if X>x or y!=Y or rise:
                            print(root.name,'ms',A,a,'total',x,X,'recent',hex(y),hex(Y),
                                  'delta40',g-G,'rise',rise,'dispatch',dispatch)
                        if X==x+1:
                            totals['single']+=1
                            totals['single_flat']+=flat
                            if (y&255)==3 and rise:
                                if (Y&255)==4:
                                    totals['fourth_visible_with_rise']+=1
                                elif (Y&255)==0:
                                    totals['possible_fourth_already_cleared']+=1
                        if X==x and (y&255)==4 and (Y&255)==0:
                            totals['clear_without_new_recovery']+=1
                if rise:
                    print(root.name,'ticks',T,t,'counts',G,g,'phases',P,p,
                          'governor',V,gov,'dispatch',dispatch)
        prev=a,t,g,p,u,b,gov
    # Compare disjoint intervals with one adjacent sample on either
    # side to allow for pre-detection and delayed restart. Do not select
    # by graph output. Omit edges and gaps without both neighbours.
    for i,(_,graphs_elapsed,ms) in intervals.items():
        if i-1 not in intervals or i+1 not in intervals:
            continue
        kinds=set().union(*(intervals[k][0] for k in (i-1,i,i+1)))
        name='mixed' if len(kinds)>1 else next(iter(kinds),'quiet')
        totals[name+'_ms']+=ms
        totals[name+'_graphs']+=graphs_elapsed
    print(root.name,dict(totals))
    return totals

if __name__=='__main__':
    total=Counter()
    for path in sys.argv[1:]:
        total.update(summarize(Path(path)))
    print('all',dict(total))
