"""QEMU/PTy/fake-pool replay of same-job seed renewal and proof ambiguity."""
from __future__ import annotations

from binascii import crc_hqx
import json
import os
from pathlib import Path
import pty
import socket
import subprocess
import sys
import tempfile
import threading

HERE = Path(__file__).resolve().parent
WORKSPACE = Path(os.environ.get("G1_RESEARCH_WORKSPACE", "/mnt/c/G1MiniReverse"))
HOST = WORKSPACE / "outputs/custom-pipeline-overnight/host"
ROOT = WORKSPACE / "outputs/custom-pipeline-overnight"
sys.path.insert(0, str(HOST))
from replay_host import ROOTFS, RUNTIME, A4, REPLY, ACK, read_exact  # noqa: E402
sys.path.insert(0, str(WORKSPACE / "g1m-custom-firmware/tools/measurement"))
from hour_v3_lib.proof import materialize_g1_header, verify_cuckatoo32  # noqa: E402

V3 = HOST / "hour60_operator_candidate_v3"
ARCHIVE = ROOT / "hardware/runs/hour-v3-lane1-20261204-134455z/attempt-archive/stage/hour-attempt/receipts"
WORK4 = (ARCHIVE / "cmd00.frames").read_bytes()[3 * 260:4 * 260]
RAW_RESULTS = (ARCHIVE / "cmd04.frames").read_bytes()
PREPOW = WORK4[4:242]
assert len(WORK4) == 260 and len(PREPOW) == 238


def frame(command: int, payload: bytes) -> bytes:
    body = bytes((command, 0)) + payload
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


def result(index: int) -> bytes:
    original = RAW_RESULTS[index * 186:(index + 1) * 186]
    assert len(original) == 186
    body = original[2:180] + bytes.fromhex("15230000")
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


def run(cross_job: bool) -> dict:
    result_frames = [result(1), result(2)] if cross_job else [result(1), result(2), result(2)]
    works_expected = len(result_frames)
    old_job = dict(job_id=17, height=123, difficulty=1, pre_pow=PREPOW.hex())
    new_job = dict(old_job, job_id=18)
    with tempfile.TemporaryDirectory(prefix="g1-samejob-replay-") as temp:
        directory = Path(temp)
        receipts = directory / "receipts"; receipts.mkdir()
        marker = directory / "marker"
        reader = directory / "reader.sh"
        health = directory / "health.sh"
        relay = directory / "relay.sh"
        config = directory / "pool.json"
        reader.write_text(f"#!/bin/sh\nvalue=$(cat '{marker}' 2>/dev/null)\n"
                          "[ -n \"$value\" ] || exit 1\n"
                          "printf 'witness_read_value register=0x4f000208 value=0x%s\\n' \"$value\"\n")
        health.write_text("#!/bin/sh\nexit 0\n")
        relay.write_text(f"#!/bin/sh\nexec qemu-arm -cpu cortex-a7 '{HOST / 'tcp_relay_hour_compact.arm'}' \"$@\"\n")
        for path in (reader, health, relay): path.chmod(0o700)
        listener = socket.socket(); listener.bind(("127.0.0.1", 0)); listener.listen(1)
        config.write_text(json.dumps(dict(url=f"stratum+tcp://localhost:{listener.getsockname()[1]}",
                                          user="offline", password="x")))
        master, slave = pty.openpty(); tty = os.ttyname(slave)
        errors: list[Exception] = []
        work_frames: list[bytes] = []
        submits: list[dict] = []
        first_submit = threading.Event()
        new_job_sent = threading.Event()

        def pool() -> None:
            try:
                conn, _ = listener.accept()
                with conn, conn.makefile("rwb", buffering=0) as stream:
                    while True:
                        line = stream.readline()
                        if not line: return
                        request = json.loads(line)
                        method = request.get("method")
                        if method == "login":
                            stream.write(json.dumps(dict(id=request["id"], result="ok", error=None)).encode() + b"\n")
                        elif method == "getjobtemplate":
                            stream.write(json.dumps(dict(id=request["id"], result=old_job, error=None)).encode() + b"\n")
                        elif method == "submit":
                            params = request["params"]
                            assert params["height"] == 123 and params["job_id"] == 17
                            assert params["edge_bits"] == 32 and len(params["pow"]) == 42
                            nonce = int(params["nonce"]).to_bytes(8, "big")
                            assert verify_cuckatoo32(materialize_g1_header(PREPOW, nonce),
                                                     params["pow"]).valid
                            submits.append(request)
                            stream.write(json.dumps(dict(id=request["id"], result="ok", error=None)).encode() + b"\n")
                            if len(submits) == 1:
                                first_submit.set()
                                if cross_job:
                                    stream.write(json.dumps(dict(method="job", params=new_job)).encode() + b"\n")
                                    new_job_sent.set()
            except Exception as exc:
                errors.append(exc)

        def mcu() -> None:
            try:
                assert read_exact(master, 8) == A4
                os.write(master, REPLY)
                marker.write_text("4dc10001")
                for i, proof in enumerate(result_frames):
                    work = read_exact(master, 260, seconds=8)
                    work_frames.append(work)
                    assert work[:4] == b"\xff\x55\x00\x00"
                    assert work[4:242] == PREPOW and work[250:258] == (1).to_bytes(8, "big")
                    assert (work[244] & 0x30) == 0x10 and work[245] == 0
                    assert crc_hqx(work[2:-2], 0) == int.from_bytes(work[-2:], "big")
                    os.write(master, frame(3, bytes.fromhex("1523")))
                    os.write(master, frame(1, bytes.fromhex("a1a1")))
                    os.write(master, proof)
                    assert read_exact(master, 8) == ACK
                    if i + 1 < works_expected:
                        if cross_job and i == 0:
                            assert new_job_sent.wait(5)
                        marker.write_text(f"{0x4dc10000 + i + 2:08x}")
                assert len({w[242:250] for w in work_frames}) == works_expected
            except Exception as exc:
                errors.append(exc)

        tp = threading.Thread(target=pool, daemon=True)
        tm = threading.Thread(target=mcu, daemon=True)
        tp.start(); tm.start()
        env = dict(os.environ)
        env.update(G1_HOST_OFFLINE="1", G1_POOL_CONFIG_JSON=str(config), G1_RUN_DIR=str(receipts),
                   G1_BOUNDED_PROOF=str(V3 / "bounded_proof_exec.x86"),
                   G1_NO_PROOF_REFRESH_SECONDS="60", G1_REQUIRE_DISTINCT_PREPOW="0" if cross_job else "1",
                   G1_MIN_NO_PROOF_DWELL_SECONDS="20",
                   LUA_PATH=f"{ROOTFS}/usr/lib/lua/?.lua;{ROOTFS}/usr/lib/lua/?/init.lua",
                   LUA_CPATH=f"{ROOTFS}/usr/lib/lua/?.so",
                   LD_LIBRARY_PATH=f"{ROOTFS}/lib:{ROOTFS}/usr/lib")
        command = ["qemu-arm", "-L", str(RUNTIME), str(ROOTFS / "usr/bin/lua"),
                   str(HERE / "custom_mcu_host_async_samejob_v1.lua"), tty, str(reader),
                   str(HOST / "proof_gate_lane_agnostic.arm"), str(health), str(works_expected),
                   "20", str(relay), str(HOST / "bounded_reader.x86")]
        try:
            completed = subprocess.run(command, env=env, text=True, errors="replace",
                                       capture_output=True, timeout=25)
        finally:
            listener.close(); os.close(slave); os.close(master)
        tp.join(1); tm.join(1)
        assert not errors, errors
        events = [json.loads(line) for line in completed.stdout.splitlines() if line.strip()]
        assert completed.returncode == 0, (completed.returncode, completed.stderr, events)
        dispatches = [e for e in events if e["event"] == "work_dispatch"]
        assert len(dispatches) == works_expected
        assert dispatches[0]["reason"] == "initial_or_post_result"
        assert dispatches[1]["reason"] == ("initial_or_post_result" if cross_job else "same_job_seed_after_result")
        assert dispatches[1]["monotonic_ns"] - dispatches[0]["monotonic_ns"] < 20_000_000_000
        proofs = [e for e in events if e["event"] == "proof_candidates"]
        assert len(proofs) == works_expected
        assert proofs[0]["matched_generations"] == [1]
        assert proofs[1]["matched_generations"] == [1, 2]
        assert proofs[1]["considered_work_count"] == 2
        assert proofs[1]["checked_work_count"] == 1, "same-prepow alias repeated expensive native validation"
        assert proofs[1]["attribution_class"] == ("unresolved" if cross_job else "same_job_equivalent")
        responses = [e for e in events if e["event"] == "pool_response"]
        quarantined = [e for e in events if e["event"] == "result_quarantined"]
        assert all(e["pool_accepted"] for e in responses)
        if cross_job:
            assert len(submits) == len(responses) == 1
            assert quarantined[0]["reason"] == "ambiguous_generation"
        else:
            assert len(submits) == len(responses) == 2
            assert len(proofs) == 3 and proofs[2]["matched_generations"] == [1, 2, 3]
            assert proofs[2]["considered_work_count"] == 3 and proofs[2]["checked_work_count"] == 1
            assert quarantined[0]["reason"] == "duplicate_result"
            assert responses[1]["attribution_class"] == "same_job_equivalent"
            assert responses[1]["equivalent_generations"] == [1, 2]
        assert (receipts / "cmd00.frames").read_bytes() == b"".join(work_frames)
        assert (receipts / "cmd05.frames").read_bytes() == ACK * works_expected
        return dict(case="cross_job_ambiguous" if cross_job else "same_job_two_valid_duplicate",
                    work_frames=works_expected, unique_seeds=works_expected,
                    pool_accepted=len(responses), quarantined=[e["reason"] for e in quarantined])


if __name__ == "__main__":
    print(json.dumps([run(False), run(True)], indent=2))
