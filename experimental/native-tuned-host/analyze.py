"""Summarize one exported tuned session. Receipt audit is a separate required check."""
from pathlib import Path
import csv, json, re, sys
from hashlib import sha256

if not __debug__:
    raise SystemExit("Receipt checks require Python assertions enabled")

def counters(lines,start,end):
    assert 0<start<end
    duration=end-start
    samples=[]
    for line in lines:
        pid,a,x,g,w,p,y,b=map(int,line.split())
        if a/1000>=start and b/1000<=end:
            samples.append((pid,(a+b)/2000,x,g,w,p,y,b-a))
    assert len({r[0] for r in samples})==1
    ok=[]
    for a,b in zip(samples,samples[1:]):
        dt=b[1]-a[1]
        if (0<dt<=3 and max(a[7],b[7])<=50 and b[3]>=a[3] and
                a[2]<=a[6]<b[2]<=b[6] and abs(b[2]-a[2]-999*dt)<=50):
            ok.append((a,b))
    seconds=sum(b[1]-a[1] for a,b in ok)
    delta=sum(b[3]-a[3] for a,b in ok)
    assert seconds>0
    result=dict(duration_s=duration,graph_delta=delta,covered_s=seconds,
                coverage=seconds/duration,candidate_graphs_s=delta/seconds,invalid_intervals=len(samples)-1-len(ok))
    # A change is interval censored. Never join across an invalid sample
    # pair or assume an unchanged word means no window boundary occurred.
    changes=[]
    prev=None
    tail=None
    for a,b in ok:
        if tail!=a:
            prev=None
        tail=b
        if a[4]==b[4]:
            continue
        lo=a[1]-a[7]/2000
        hi=b[1]+b[7]/2000
        change=dict(before=a[4],after=b[4],relative_s=[lo-start,hi-start])
        if prev and b[4] and a[4]:
            left,right,g0,g1=prev
            change.update(change_spacing_s=[lo-right,hi-left],
                          cumulative_delta_bounds=[a[3]-g1,b[3]-g0])
        changes.append(change)
        prev=(lo,hi,a[3],b[3])
    result['window_changes']=changes
    return result,ok

def energy(root,start,end):
    assert 0<start<end
    duration=end-start
    result={}
    # Bracket controller UTC with the device's uptime. Timestamp quantization
    # and meter reporting latency preclude sub-second power attribution.
    brackets=re.findall(r'^start=(\d+)\nup=([\d.]+)\n(?:(?!^start=).)*?^end=(\d+)',(root/'status.txt').read_text(),re.M|re.S)
    if brackets:
        lo=max(int(a)/1000-float(t)-.01 for a,t,b in brackets)
        hi=min(int(b)/1000-float(t) for a,t,b in brackets)
        power=[(float(r['unix_s']),float(r['watts'])) for r in csv.DictReader((root/'power.csv').open()) if r['output']=='True']
        if lo<=hi:
            estimates=[]
            for offset in [lo,(lo+hi)/2,hi]:
                spans=[(max(0,min(end+offset,b)-max(start+offset,a)),(x+y)/2)
                       for (a,x),(b,y) in zip(power,power[1:]) if 0<b-a<=3]
                covered=sum(t for t,w in spans)
                if abs(covered-duration)<.01:
                    estimates.append(sum(t*w for t,w in spans)/3600)
            if len(estimates)==3:
                result.update(estimated_Wh=estimates[1],mean_W=estimates[1]*3600/duration,
                              alignment_span_s=hi-lo)
    return result

def work_coverage(path, session, trace, ledger):
    """Validate private tuned writes without printing headers or nonces."""
    from binascii import crc_hqx
    lines=path.read_text(encoding="ascii").splitlines()
    jobs=[e for e in trace if e["event"]=="dispatch"]
    assert lines[0]==f"G1WORK1 session={session} rows={len(jobs)} overflow=0"
    assert lines[-1]=="END" and len(lines)==len(jobs)+2
    frames={}
    for e,line in zip(jobs,lines[1:-1]):
        ns,gen,assignment,sent,data=line.split()
        assert (ns,gen,assignment)==tuple(e[k] for k in ("monotonic_ns","generation","assignment"))
        frame=bytes.fromhex(data)
        assert int(sent)==len(frame)==260 and frame[:4]==bytes([255,85,0,0])
        assert crc_hqx(frame[2:-2],0)==int.from_bytes(frame[-2:],"big")
        key=(int(gen),int(assignment))
        assert key not in frames
        frames[key]=frame
    seen=set()
    for offset in range(24,len(ledger),512):
        row=ledger[offset:offset+512]
        key=(int.from_bytes(row[28:32],"big"),int.from_bytes(row[16:24],"big"))
        assert frames[key]==row[60:320]
        seen.add(key)
    return dict(writes=len(frames),with_ledger_rows=len(seen),without_ledger_rows=len(frames)-len(seen))

def analyze(root):
    path,=root.glob("tuned-*.json")
    s=json.loads(path.read_text())
    assert path.stem==f"tuned-{s['session']:08x}"
    start,end=s['first_dispatch_ns']/1e9,s['end_ns']/1e9
    assert 0<start<end
    duration=end-start
    result,ok=counters((root/"graphs").read_text().splitlines(),start,end)
    result.update(session=s['session'],dispatches=s['jobs'],difficulty_h=s['difficulty']*3600/duration,
                  verified_to_socket=s['sent'],qualified_recoveries=None,ready_events=None,queue_losses=None)
    ledger=path.with_suffix('').read_bytes()
    assert len(ledger)>=24 and (len(ledger)-24)%512==0
    identities={}
    for offset in range(24,len(ledger),512):
        row=ledger[offset:offset+512]
        assert int.from_bytes(row[24:28],"big")==s["session"]
        seq=int.from_bytes(row[52:56],"big")
        header,proof=row[64:302],row[324:500]
        identities[seq]=dict(identity=sha256(header+proof).hexdigest(),
             assignment=int.from_bytes(row[16:24],"big"),generation=int.from_bytes(row[28:32],"big"),
             field=int.from_bytes(row[502:504],"big"))
    fields=[]
    for line in path.with_suffix('.fields').read_text().splitlines():
        ns,seq,job,word=map(int,line.split())
        pairs=[(a,b) for a,b in ok if a[1]<=ns/1e9<b[1]]
        observed=None
        if pairs and pairs[0][0][4]==pairs[0][1][4]: observed=pairs[0][0][4]
        ref=identities.get(seq)
        if ref:
            assert ref['generation']==job and ref['field']==word
        fields.append(dict(proof=seq,job=job,word=word,bracketing_window=observed,ledger=ref))
    result['fields']=fields
    events=path.with_suffix('.events')
    if events.exists():
        trace=list(csv.DictReader(events.open()))
        assert all(int(e['session'])==s['session'] and int(e['sequence'])==i for i,e in enumerate(trace,1))
        assert trace[-1]['event']=='end_dropped_rows'
        result['dropped_rows']=int(trace[-1]['value'])
        result['trace_rows']=len(trace)-1
        # A scheduled S29 handoff can end in 71. Only the explicit
        # release observation distinguishes this from earlier faults.
        released=s['exit']==71 and any(e['event']=='release_seen' for e in trace)
        result['event_counts_checked']=not result['dropped_rows'] and (not s['exit'] or released)
        if result['event_counts_checked']:
            for name,key in [('dispatch','jobs'),('received','frames'),('ack_write','ack_writes'),('accepted','accepted'),('socket_written','sent')]:
                assert sum(e['event']==name for e in trace)==s[key],name
            assert sum(int(e['value']) for e in trace if e['event']=='accepted')==s['difficulty']
            work=path.with_suffix('.work')
            if work.exists():
                result['work_coverage']=work_coverage(work,s['session'],trace,ledger)
            written={}
            accepted=set()
            for e in trace:
                if e['event'] not in ('socket_written','accepted','rejected','stale'): continue
                ref=identities[int(e['proof'])]
                assert ref['generation']==int(e['generation']) and ref['assignment']==int(e['assignment'])
                request=int(e['request'])
                key=(ref['identity'],int(e['value']))
                if e['event']=='socket_written':
                    assert request and request not in written
                    written[request]=key
                else:
                    assert written.pop(request)==key
                    if e['event']=='accepted':
                        assert ref['identity'] not in accepted
                        accepted.add(ref['identity'])
            assert len(written)<=s['unknown']
            result['unique_accepted_proofs']=len(accepted)

    result.update(energy(root,start,end))
    if result.get('estimated_Wh'):
        result['difficulty_kWh']=s['difficulty']*1000/result['estimated_Wh']
    return result

if __name__=='__main__':
    print(json.dumps(analyze(Path(sys.argv[1])),indent=2))
