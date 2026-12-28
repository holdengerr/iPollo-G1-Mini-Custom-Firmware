"""Saved QEMU compact fixtures and deliberate event-identity corruptions."""
from copy import deepcopy
import json
from pathlib import Path
import tempfile

from hour_v3_audit import audit

HERE=Path(__file__).resolve().parent
GOOD=HERE/'fixtures/hour_v3_compact/compact'
STALE=HERE/'fixtures/hour_v3_compact/stale'
DUPLICATE=HERE/'fixtures/hour_v3_compact/duplicate'

def rows(path):
    return [json.loads(x) for x in (path/'EVENTS.jsonl').read_text().splitlines() if x]

def trial(base, change):
    with tempfile.TemporaryDirectory(prefix='hour-audit-test-') as td:
        path=Path(td)/'EVENTS.jsonl'; data=rows(base); change(data)
        path.write_text(''.join(json.dumps(x)+'\n' for x in data))
        return audit(base/'receipts',path)

def rejected(base,change,label):
    try: trial(base,change)
    except ValueError: return
    raise AssertionError(label+' was admitted')

def main():
    good=audit(GOOD/'receipts',GOOD/'EVENTS.jsonl')
    assert good['work_count']==2 and good['proof_count']==good['ack_count']==good['pool_accepted']==1
    assert good['accepted_difficulty_sum']=='21' and good['proofs'][0]['independent_matches']==[2]
    assert good['stock_stop_to_recovery_window'] is None
    stale=audit(STALE/'receipts',STALE/'EVENTS.jsonl')
    assert stale['pool_accepted']==0 and stale['quarantine_counts']=={'stale_height':1}
    assert stale['proofs'][0]['independent_matches']==[1]
    repeated=audit(DUPLICATE/'receipts',DUPLICATE/'EVENTS.jsonl')
    assert repeated['proof_count']==repeated['ack_count']==2 and repeated['pool_accepted']==1
    assert repeated['proofs'][0]['disposition']=='submitted'
    assert repeated['proofs'][1]['disposition']=='quarantined'
    assert repeated['quarantine_counts']=={'duplicate_result':1}
    def wrong_work(data):
        submit=next(x for x in data if x['event']=='pool_submit')
        dispatch=next(x for x in data if x['event']=='work_dispatch')
        submit['generation_id']=1; submit['cmd00_sha256']=dispatch['cmd00_sha256']
    rejected(GOOD,wrong_work,'wrong exact work')
    def duplicate(data):
        response=next(x for x in data if x['event']=='pool_response')
        data.append(deepcopy(response))
    rejected(GOOD,duplicate,'duplicate pool response')
    def pending(data):
        data[:]=[x for x in data if x['event']!='pool_response']
    unresolved=trial(GOOD,pending)
    assert unresolved['pool_accepted']==0 and unresolved['pending_submit_ids']==['1000']
    boot=rows(GOOD)[0]['run_id'][:36]
    window=dict(timebase='target_monotonic_same_boot',boot_id=boot,
                stock_stop_monotonic_ns=1000000000,
                stock_recovery_verified_monotonic_ns=6000000000,
                stop_source='synthetic_test_stop',recovery_source='synthetic_test_recovery')
    with_window=audit(GOOD/'receipts',GOOD/'EVENTS.jsonl',window)
    assert with_window['stock_stop_to_recovery_window']['duration_seconds']=='5'
    assert with_window['accepted_difficulty_per_stop_to_recovery_hour']=='15120'
    print('PASS compact exact-work/ACK/pool; stale quarantine; wrong-work/duplicate reject; pending and two windows')

if __name__=='__main__': main()
