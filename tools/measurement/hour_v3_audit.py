"""Independent, offline audit of compact hour-v3 host frame/event ledgers.

Usage: hour_v3_audit.py RECEIPTS_DIR EVENTS.jsonl [WINDOW.json]
WINDOW.json is optional and must use same-boot target monotonic timestamps.
"""
from __future__ import annotations

from collections import Counter
from decimal import Decimal, InvalidOperation
from hashlib import sha256
import json
from pathlib import Path
import sys

from hour_v3_lib.proof import materialize_g1_header, verify_cuckatoo32
from hour_v3_lib.wire import parse_result, parse_work

ACK = bytes.fromhex('ff550500a5a5bb81')

def need(ok, message):
    if not ok: raise ValueError(message)

def frames(path: Path, size: int):
    raw=path.read_bytes() if path.exists() else b''
    need(len(raw)%size==0,f'{path.name} is not a packed {size}-byte ledger')
    return [raw[i:i+size] for i in range(0,len(raw),size)]

def events_from(path: Path):
    rows=[]; nonjson=0
    for line in path.read_text(encoding='utf-8',errors='replace').splitlines():
        if not line.strip(): continue
        if not line.startswith('{'):
            nonjson+=1; continue
        try: row=json.loads(line)
        except json.JSONDecodeError as exc: raise ValueError('malformed JSON event') from exc
        need(isinstance(row,dict) and isinstance(row.get('event'),str),'invalid event object')
        rows.append(row)
    return rows,nonjson

def decimal_positive(value):
    try: x=Decimal(str(value))
    except (InvalidOperation,TypeError) as exc: raise ValueError('invalid exact difficulty') from exc
    need(x.is_finite() and x>0,'invalid exact difficulty')
    return x

def by_event(rows,name): return [x for x in rows if x['event']==name]

def audit(receipts: Path, events_path: Path, window: dict|None=None):
    rows,nonjson=events_from(events_path)
    works_raw=frames(receipts/'cmd00.frames',260)
    results_raw=frames(receipts/'cmd04.frames',186)
    acks_raw=frames(receipts/'cmd05.frames',8)
    works=[parse_work(x) for x in works_raw]
    results=[parse_result(x) for x in results_raw]
    need(all(w.node==0 for w in works) and all(r.node==0 for r in results),
         'hour-v3 frames require node zero')
    dispatch=by_event(rows,'work_dispatch')
    need(len(works)==len(dispatch),'CMD00 ledger and dispatch event count differ')
    for i,(work,event) in enumerate(zip(works,dispatch),1):
        need(event['generation_id']==i and event['cmd00_sha256']==work.sha256,
             f'CMD00 generation/hash mismatch at {i}')
        need(event['seed_hex']==work.seed.hex(),f'CMD00 seed mismatch at {i}')
    ack_events=by_event(rows,'cmd05_enqueued')
    proof_events=by_event(rows,'proof_candidates')
    need(len(results)==len(acks_raw)==len(ack_events)==len(proof_events),
         'CMD04/CMD05/proof event count differs; preserve as incomplete archive')
    need(all(x==ACK for x in acks_raw),'CMD05 ledger has a nonexact ACK')
    uart=(receipts/'uart.rx.raw').read_bytes() if (receipts/'uart.rx.raw').exists() else b''
    cursor=0
    proof_rows=[]; severe=[]; signatures=set(); submits=by_event(rows,'pool_submit')
    quarantines=by_event(rows,'result_quarantined')
    proof_positions=[j for j,e in enumerate(rows) if e['event']=='proof_candidates']
    used_outcomes=set()
    for i,(result,raw,ack,pe) in enumerate(zip(results,results_raw,ack_events,proof_events),1):
        result_hash=result.sha256
        proof_hash=sha256(raw[12:180]).hexdigest()
        signature=sha256(raw[4:180]).hexdigest()
        need(pe['cmd04_sha256']==result_hash and pe['proof_sha256']==proof_hash,
             f'proof event hash mismatch at {i}')
        need(ack['raw_frame_hex']==ACK.hex() and int(ack['monotonic_ns'])<=int(pe['monotonic_ns']),
             f'ACK/event ordering mismatch at {i}')
        found=uart.find(raw,cursor)
        need(found>=0,f'CMD04 {i} missing from raw UART ledger')
        cursor=found+len(raw)
        matches=[]; reasons={}
        result_lane=(result.nonce[2]>>4)&3
        for g,work in enumerate(works,1):
            work_lane=(work.seed[2]>>4)&3
            verdict=verify_cuckatoo32(materialize_g1_header(work.prepow,result.nonce),result.edges)
            if verdict.valid and work_lane==result_lane and result_lane in (1,2,3): matches.append(g)
            elif verdict.valid: reasons[str(g)]='valid_cycle_but_lane_mismatch'
        host_matches=list(pe.get('matched_generations',[]))
        if set(host_matches)-set(matches): severe.append(f'proof {i}: host claimed invalid generation')
        # A repeated CMD04 can have the same hash. Pair its disposition by
        # event interval, never by hash alone.
        left=proof_positions[i-1]+1
        right=proof_positions[i] if i<len(proof_positions) else len(rows)
        outcomes=[(j,e) for j,e in enumerate(rows[left:right],left)
                  if e['event'] in ('pool_submit','result_quarantined')]
        need(len(outcomes)<=1,f'proof {i} has multiple dispositions')
        submit=quarantine=None
        if outcomes:
            j,e=outcomes[0]; used_outcomes.add(j)
            need(e['cmd04_sha256']==result_hash,f'proof {i} disposition hash mismatch')
            if e['event']=='pool_submit': submit=e
            else: quarantine=e
        if submit:
            g=int(submit['generation_id'])
            need(g in matches and len(matches)==1,f'pool submit is not uniquely exact-work valid at proof {i}')
            work_event=dispatch[g-1]
            for key in ('cmd00_sha256','pool_generation','pool_job_id','height','difficulty'):
                need(submit.get(key)==work_event.get(key),f'submit {key} differs from work {g}')
            need(submit['cmd04_sha256']==result_hash and submit['nonce_hex']==result.nonce.hex()
                 and submit['proof_sha256']==proof_hash and submit['proof_signature']==signature,
                 f'submit proof identity differs at {i}')
            need(int(pe['monotonic_ns'])<=int(submit['submit_monotonic_ns']),
                 f'submit precedes validation at {i}')
            need(signature not in signatures,f'duplicate proof signature submitted at {i}')
            signatures.add(signature)
        proof_rows.append(dict(index=i,cmd04_sha256=result_hash,nonce_hex=result.nonce.hex(),
                               proof_sha256=proof_hash,signature=signature,
                               independent_matches=matches,host_matches=host_matches,
                               ack_enqueued_ns=int(ack['monotonic_ns']),
                               disposition='submitted' if submit else 'quarantined' if quarantine else 'unresolved',
                               quarantine_reason=quarantine.get('reason') if quarantine else None,
                               submitted_generation=int(submit['generation_id']) if submit else None,
                               lane=result_lane,other_math=reasons))
    all_outcomes={j for j,e in enumerate(rows) if e['event'] in ('pool_submit','result_quarantined')}
    need(used_outcomes==all_outcomes,'unbound submit/quarantine event')
    submit_by_id={}
    for s in submits:
        key=str(s['submit_id']); need(key not in submit_by_id,'duplicate submit_id')
        submit_by_id[key]=s
    responses=[]; responded=set(); unobserved=set(); accepted_sum=Decimal(0)
    for e in by_event(rows,'pool_response'):
        key=str(e['submit_id']); need(key in submit_by_id and key not in responded,'orphan/duplicate pool response')
        s=submit_by_id[key]; responded.add(key)
        need(type(e.get('pool_accepted')) is bool,'pool response accepted flag invalid')
        for field in ('generation_id','pool_generation','pool_job_id','height','difficulty',
                      'cmd00_sha256','cmd04_sha256','nonce_hex','proof_sha256','proof_signature','submit_monotonic_ns'):
            need(e.get(field)==s.get(field),f'pool response {field} differs from submit {key}')
        need(int(e['response_monotonic_ns'])>=int(s['submit_monotonic_ns']),'negative response latency')
        if e['pool_accepted']: accepted_sum+=decimal_positive(e['difficulty'])
        responses.append(dict(submit_id=key,accepted=e['pool_accepted'],
                              rejection_text=e.get('rejection_text',''),
                              generation=int(e['generation_id']),
                              difficulty=str(e['difficulty']),
                              response_ns=int(e['response_monotonic_ns'])))
    for e in by_event(rows,'pool_response_unobserved'):
        key=str(e['submit_id']);need(key in submit_by_id and key not in responded,'bad unobserved response')
        unobserved.add(key)
    starts=by_event(rows,'run_start'); ends=by_event(rows,'run_end')
    need(len(starts)==1 and len(ends)<=1,'run start/end count invalid')
    start=int(starts[0]['monotonic_ns']); end=int(ends[0]['monotonic_ns']) if ends else None
    need(end is None or end>start,'host window invalid')
    host_accepted_sum=sum((decimal_positive(x['difficulty']) for x in responses
                           if x['accepted'] and end is not None and
                           start<=x['response_ns']<=end),Decimal(0))
    host_rate=(host_accepted_sum*Decimal(3600)*Decimal(10**9)/Decimal(end-start)
               if end is not None else None)
    stop_rate=None; stop_window=None; stop_accepted_sum=None
    if window is not None:
        need(window.get('timebase')=='target_monotonic_same_boot','window timebase unqualified')
        need(window.get('boot_id')==starts[0]['run_id'][:36],'window boot differs from run')
        stop=int(window['stock_stop_monotonic_ns']); recovered=int(window['stock_recovery_verified_monotonic_ns'])
        need(stop>0 and stop<=start and recovered>=(end or start),'stop/recovery window ordering invalid')
        need(window.get('stop_source') and window.get('recovery_source'),'window provenance missing')
        stop_window=dict(start_ns=stop,end_ns=recovered,duration_seconds=str(Decimal(recovered-stop)/10**9))
        stop_accepted_sum=sum((decimal_positive(x['difficulty']) for x in responses
                               if x['accepted'] and stop<=x['response_ns']<=recovered),Decimal(0))
        stop_rate=stop_accepted_sum*Decimal(3600)*Decimal(10**9)/Decimal(recovered-stop)
    return dict(schema='g1mini-hour-v3-independent-audit-v1',source='offline frame/event audit',
                work_count=len(works),proof_count=len(results),proofs=proof_rows,
                ack_count=len(acks_raw),submit_count=len(submits),responses=responses,
                pool_accepted=sum(x['accepted'] for x in responses),
                pool_rejected=sum(not x['accepted'] for x in responses),
                pool_unobserved_ids=sorted(unobserved),
                pending_submit_ids=sorted(set(submit_by_id)-responded-unobserved),
                quarantine_counts=dict(Counter(x['reason'] for x in quarantines)),
                accepted_difficulty_sum=str(accepted_sum),
                accepted_difficulty_in_host_window=str(host_accepted_sum) if end is not None else None,
                host_window=dict(start_ns=start,end_ns=end,
                                 duration_seconds=str(Decimal(end-start)/10**9) if end else None,
                                 accepted_difficulty_per_hour=str(host_rate) if host_rate is not None else None),
                stock_stop_to_recovery_window=stop_window,
                accepted_difficulty_in_stop_to_recovery_window=(str(stop_accepted_sum)
                    if stop_accepted_sum is not None else None),
                accepted_difficulty_per_stop_to_recovery_hour=str(stop_rate) if stop_rate is not None else None,
                nonjson_event_lines=nonjson,severe_findings=severe,
                notes=['Pool acceptance is credited only from captured pool_response events.',
                       'Missing stop/recovery monotonic receipts leave that denominator unresolved.'])

def main():
    if len(sys.argv) not in (3,4): raise SystemExit(__doc__)
    window=json.loads(Path(sys.argv[3]).read_text()) if len(sys.argv)==4 else None
    print(json.dumps(audit(Path(sys.argv[1]),Path(sys.argv[2]),window),indent=2,sort_keys=True))

if __name__=='__main__': main()
