"""Run the existing QEMU/PTy/fake-pool harness with two focused anomaly injections.

The frozen replay source and host are read-only. Exact source anchors are checked;
the transformations exist only in this test process.
"""
import json
import os
from pathlib import Path

REPLAY = Path(os.environ["G1_FROZEN_REPLAY"])
source = REPLAY.read_text(encoding="utf-8")


def one(old, new):
    global source
    if source.count(old) != 1:
        raise AssertionError("frozen replay anchor mismatch: " + old[:75])
    source = source.replace(old, new, 1)


one('bulk_results: bool = False, late_pool_update: bool = False) -> dict:',
    'bulk_results: bool = False, late_pool_update: bool = False,\n'
    '        prior_during_acceptance: bool = False, malformed_suffix: bool = False,\n'
    '        wrong_witness: bool = False) -> dict:')
one('count = 205 if bulk or late_pool_update else',
    'count = 2 if prior_during_acceptance or malformed_suffix or wrong_witness else 205 if bulk or late_pool_update else')
one('elif late or stale or reconnect:',
    'elif late or stale or reconnect or prior_during_acceptance or malformed_suffix or wrong_witness:')
one('                    os.write(master, cmd03())',
    '''                    if i == 1 and (prior_during_acceptance or malformed_suffix or wrong_witness):
                        marker.write_text("4dc10002" if wrong_witness else os.environ.get("G1_PRIOR_MARKER","4dc30001"))
                        if prior_during_acceptance or wrong_witness:
                            os.write(master, RESULT_ASYNC)
                            if prior_during_acceptance: assert read_exact(master, 8) == ACK
                            else: threading.Event().wait(3.5)
                        else:
                            suffix = Path(os.environ["G1_SAVED_UART"]).read_bytes()[3140:]
                            assert len(suffix) == 65 and suffix[:5] == bytes.fromhex("ff00550400")
                            os.write(master, suffix)
                            threading.Event().wait(3.5)
                        return
                    os.write(master, cmd03())''')
one('str(V3 / "custom_mcu_host_async_compact_v3.lua"), tty',
    'os.environ["G1_CANDIDATE_HOST"], tty')
one('        if errors: raise AssertionError((errors, result.returncode, result.stdout, result.stderr))',
    '''        if prior_during_acceptance or malformed_suffix or wrong_witness:
            events = [json.loads(line) for line in result.stdout.splitlines() if line.strip()]
            assert result.returncode != 0 and len(frames) == 2, (result.returncode, frames, events, result.stderr)
            assert [e["generation_id"] for e in events if e["event"] == "work_accepted"] == [1]
            assert not [e for e in events if e["event"] == "pool_submit"]
            if prior_during_acceptance:
                prior = [e for e in events if e["event"] == "prior_cmd04_during_cmd01"]
                assert len(prior) == 1 and prior[0]["awaiting_generation"] == 2
                assert prior[0]["matched_generation"] == 1 and prior[0]["exact_verified"] is True
                acked = [e for e in events if e["event"] == "cmd05_enqueued"]
                assert len(acked) == 1 and acked[0]["acknowledged_generation"] == 1
                assert acked[0]["awaiting_generation"] == 2
                assert (receipts / "cmd04.frames").stat().st_size == 186
                assert (receipts / "cmd05.frames").stat().st_size == 8
                assert "stop before re-dispatch" in result.stderr
            else:
                assert not [e for e in events if e["event"] == "cmd05_enqueued"]
                assert not (receipts / "cmd05.frames").exists()
                if wrong_witness:
                    prior = [e for e in events if e["event"] == "prior_cmd04_during_cmd01"]
                    assert len(prior)==1 and prior[0]["exact_verified"] is True
                    assert "witness not ACK_PENDING" in result.stderr
                else:
                    assert not [e for e in events if e["event"] == "prior_cmd04_during_cmd01"]
                    assert (receipts / "uart.rx.raw").read_bytes().endswith(
                        Path(os.environ["G1_SAVED_UART"]).read_bytes()[3140:])
                    assert "CMD01 work acceptance timeout" in result.stderr
            return dict(status="pass",scenario="prior_exact" if prior_during_acceptance else "wrong_witness" if wrong_witness else "saved_suffix",
                        work_frames=len(frames),ack_frames=1 if prior_during_acceptance else 0,
                        pool_submits=0)
        if errors: raise AssertionError((errors, result.returncode, result.stdout, result.stderr))''')

namespace = {"__file__": str(REPLAY), "__name__": "focused_replay"}
exec(compile(source, str(REPLAY), "exec"), namespace)
results=[]
for marker in ("4dc30001", "4dd42101", "4dd62101", "4e601400", "51601000"):
    os.environ["G1_PRIOR_MARKER"]=marker
    item=namespace["run"](prior_during_acceptance=True)
    item["witness"]=marker
    results.append(item)
results += [namespace["run"](malformed_suffix=True),
            namespace["run"](wrong_witness=True)]
print(json.dumps(results, indent=2))
