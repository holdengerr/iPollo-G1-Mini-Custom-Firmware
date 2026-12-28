"""Focused actual-host QEMU/PTy tests; frozen replay source is never edited."""
import json
import os
from pathlib import Path

REPLAY=Path(os.environ["G1_FROZEN_REPLAY"])
source=REPLAY.read_text(encoding="utf-8")

def one(old,new):
    global source
    if source.count(old)!=1:raise AssertionError("frozen replay anchor mismatch: "+old[:75])
    source=source.replace(old,new,1)

one('bulk_results: bool = False, late_pool_update: bool = False) -> dict:',
    'bulk_results: bool = False, late_pool_update: bool = False,\n'
    '        recovery_case: str = "") -> dict:')
one('count = 205 if bulk or late_pool_update else',
    'count = 2 if recovery_case else 205 if bulk or late_pool_update else')
one('elif late or stale or reconnect:',
    'elif late or stale or reconnect or recovery_case:')
one('                                    stream.write(json.dumps(dict(method="job", params=jobs[i + 1])).encode()+b"\\n")\n                                if late_pool_update:',
    '''                                    stream.write(json.dumps(dict(method="job", params=jobs[i + 1])).encode()+b"\\n")
                                    if recovery_case == "pool_changed":
                                        assert first_ack.wait(8), "old-proof ACK not seen"
                                        newer=dict(jobs[1],job_id=99,
                                                   pre_pow=(bytes([WORK[4]^2])+WORK[5:242]).hex())
                                        stream.write(json.dumps(dict(method="job",params=newer)).encode()+b"\\n")
                                if late_pool_update:''')
one('                    os.write(master, cmd03())',
    '''                    if i == 1 and recovery_case:
                        marker.write_text("4dc30001")
                        if recovery_case in ("suffix_then_full","suffix_only"):
                            suffix=Path(os.environ["G1_SAVED_UART"]).read_bytes()[3140:]
                            assert len(suffix)==65 and suffix[:5]==bytes.fromhex("ff00550400")
                            os.write(master,suffix)
                            if recovery_case == "suffix_only":
                                threading.Event().wait(3.5)
                                return
                            threading.Event().wait(0.2)
                        os.write(master,RESULT_ASYNC)
                        assert read_exact(master,8)==ACK
                        if recovery_case == "pool_changed":
                            first_ack.set()
                            threading.Event().wait(1.0)
                            marker.write_text("4dc10002")
                            threading.Event().wait(3.3)
                            return
                        if recovery_case in ("lost_ack_duplicate","duplicate_after_arm","different_full_frame"):
                            threading.Event().wait(0.4)
                            if recovery_case == "duplicate_after_arm": marker.write_text("4dc10002")
                            if recovery_case == "different_full_frame":
                                different=bytearray(RESULT_ASYNC);different[10]^=1
                                different[-2:]=crc_hqx(different[2:-2],0).to_bytes(2,"big")
                                os.write(master,different)
                                threading.Event().wait(3.3)
                                return
                            os.write(master,RESULT_ASYNC)
                            if recovery_case == "duplicate_after_arm":
                                threading.Event().wait(3.3)
                                return
                            assert read_exact(master,8)==ACK, "bounded second ACK missing"
                            marker.write_text("4dc10002")
                            repeated=read_exact(master,260,seconds=5)
                            assert repeated==frame, "reissue after re-ACK changed CMD00"
                            os.write(master,cmd03());os.write(master,cmd01());accepted[1].set()
                            threading.Event().wait(5)
                            return
                        if recovery_case == "late_arm": threading.Event().wait(1.2)
                        marker.write_text("4dc10002")
                        repeated=read_exact(master,260,seconds=5)
                        assert repeated==frame, "reissue must be byte-identical gen2 CMD00"
                        os.write(master,cmd03());os.write(master,cmd01());accepted[1].set()
                        threading.Event().wait(5)
                        return
                    os.write(master, cmd03())''')
one('str(V3 / "custom_mcu_host_async_compact_v3.lua"), tty',
    'os.environ["G1_CANDIDATE_HOST"], tty')
one('"3600" if external_cutoff else "8" if refresh else "240" if bulk or bulk_results or late_pool_update else "30", str(relay)',
    '"5" if recovery_case else "3600" if external_cutoff else "8" if refresh else "240" if bulk or bulk_results or late_pool_update else "30", str(relay)')
one('        if errors: raise AssertionError((errors, result.returncode, result.stdout, result.stderr))',
    '''        if recovery_case:
            events=[json.loads(line) for line in result.stdout.splitlines() if line.strip()]
            assert len(frames)==2 and not [e for e in events if e["event"]=="pool_submit"], (frames,events,result.stderr)
            if recovery_case=="suffix_only":
                assert result.returncode!=0 and "CMD01 work acceptance timeout" in result.stderr
                assert not [e for e in events if e["event"] in ("prior_cmd04_during_cmd01","cmd05_enqueued","work_reissued")]
                assert not (receipts/"cmd05.frames").exists()
                return dict(status="pass",scenario=recovery_case,acked=0,reissued=0,pool_submits=0)
            prior=[e for e in events if e["event"]=="prior_cmd04_during_cmd01"]
            assert len(prior)==1 and prior[0]["matched_generation"]==1 and prior[0]["awaiting_generation"]==2
            acked=[e for e in events if e["event"]=="cmd05_enqueued"]
            assert len(acked)==1 and acked[0]["acknowledged_generation"]==1
            assert (receipts/"cmd05.frames").stat().st_size==(16 if recovery_case=="lost_ack_duplicate" else 8)
            assert (receipts/"cmd04.frames").stat().st_size>=186
            if recovery_case=="lost_ack_duplicate":
                reacked=[e for e in events if e["event"]=="cmd05_reack_enqueued"]
                assert len(reacked)==1 and reacked[0]["acknowledged_generation"]==1
                assert (receipts/"cmd05.frames").read_bytes()==ACK+ACK
            elif recovery_case=="duplicate_after_arm":
                assert result.returncode!=0 and "no fresh prior ACK_PENDING witness" in result.stderr
                assert (receipts/"cmd05.frames").read_bytes()==ACK
                assert not [e for e in events if e["event"]=="work_reissued"]
            elif recovery_case=="different_full_frame":
                assert result.returncode!=0 and "different CMD04 during recovery; no tokenless ACK" in result.stderr
                assert (receipts/"cmd05.frames").read_bytes()==ACK
                assert [e for e in events if e["event"]=="different_cmd04_during_recovery"]
                assert not [e for e in events if e["event"] in ("work_reissued","pool_submit")]
            elif recovery_case=="pool_changed":
                assert result.returncode!=0 and "no longer pool-eligible" in result.stderr
                assert not [e for e in events if e["event"]=="work_reissued"]
                assert [e["generation_id"] for e in events if e["event"]=="work_accepted"]==[1]
            else:
                assert result.returncode!=0 and "bounded_window_expired" in result.stderr, (result.returncode,result.stderr,events)
                assert [e["generation_id"] for e in events if e["event"]=="work_accepted"]==[1,2]
                issued=[e for e in events if e["event"]=="work_reissued"]
                assert len(issued)==1 and issued[0]["generation_id"]==2 and issued[0]["attempt"]==2
                assert (receipts/"cmd00.reissue.frames").read_bytes()==frames[1]
                assert (receipts/"cmd00.frames").read_bytes()==b"".join(frames)
                assert (receipts/"cmd00.reissue.sent").read_text().startswith("G1_CMD00_REISSUED_V1 ")
                if recovery_case=="suffix_then_full":
                    assert Path(os.environ["G1_SAVED_UART"]).read_bytes()[3140:] in (receipts/"uart.rx.raw").read_bytes()
            return dict(status="pass",scenario=recovery_case,acked=len(acked)+len([e for e in events if e["event"]=="cmd05_reack_enqueued"]),
                        reissued=len([e for e in events if e["event"]=="work_reissued"]),pool_submits=0)
        if errors: raise AssertionError((errors, result.returncode, result.stdout, result.stderr))''')

namespace={"__file__":str(REPLAY),"__name__":"focused_replay"}
exec(compile(source,str(REPLAY),"exec"),namespace)
results=[]
for case in ("suffix_only","suffix_then_full","late_arm","lost_ack_duplicate","duplicate_after_arm","different_full_frame","pool_changed"):
    print("running",case,flush=True)
    results.append(namespace["run"](recovery_case=case))
print(json.dumps(results,indent=2))
