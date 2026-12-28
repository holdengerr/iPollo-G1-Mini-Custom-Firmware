"""An old cross-job math alias outside the last-16 gate must be quarantined."""
from __future__ import annotations

import json
import os
from pathlib import Path
import pty
import socket
import subprocess
import tempfile
import threading

from replay_samejob_seed import (ACK, A4, HERE, HOST, PREPOW, REPLY, ROOTFS,
                                 RUNTIME, V3, frame, read_exact, result)
from binascii import crc_hqx

COUNT = 18
JOBS = []
for index in range(COUNT):
    # Generation 18 reuses generation 1's exact prepow but has a new job ID.
    prepow = PREPOW if index in (0, COUNT - 1) else bytes((PREPOW[0] ^ index,)) + PREPOW[1:]
    JOBS.append(dict(job_id=100 + index, height=123, difficulty=1, pre_pow=prepow.hex()))
assert len({j["pre_pow"] for j in JOBS}) == COUNT - 1


def main() -> None:
    with tempfile.TemporaryDirectory(prefix="g1-old-alias-") as temp:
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
        accepted = [threading.Event() for _ in range(COUNT)]
        frames: list[bytes] = []
        submits: list[dict] = []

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
                            stream.write(json.dumps(dict(id=request["id"], result=JOBS[0], error=None)).encode() + b"\n")
                            for i in range(COUNT - 1):
                                assert accepted[i].wait(15), f"CMD01 {i+1} absent"
                                stream.write(json.dumps(dict(method="job", params=JOBS[i+1])).encode() + b"\n")
                        elif method == "submit":
                            submits.append(request)
                            stream.write(json.dumps(dict(id=request["id"], result="ok", error=None)).encode() + b"\n")
            except Exception as exc:
                errors.append(exc)

        def mcu() -> None:
            try:
                assert read_exact(master, 8) == A4
                os.write(master, REPLY)
                marker.write_text("4dc10001")
                for i, job in enumerate(JOBS):
                    work = read_exact(master, 260, seconds=15)
                    frames.append(work)
                    assert work[:4] == b"\xff\x55\x00\x00"
                    assert work[4:242].hex() == job["pre_pow"]
                    assert work[250:258] == (1).to_bytes(8, "big")
                    assert (work[244] & 0x30) == 0x10 and work[245] == 0
                    assert crc_hqx(work[2:-2], 0) == int.from_bytes(work[-2:], "big")
                    os.write(master, frame(3, bytes.fromhex("1523")))
                    os.write(master, frame(1, bytes.fromhex("a1a1")))
                    accepted[i].set()
                os.write(master, result(1))  # valid for old gen1 and current gen18
                assert read_exact(master, 8) == ACK
            except Exception as exc:
                errors.append(exc)

        tp = threading.Thread(target=pool, daemon=True)
        tm = threading.Thread(target=mcu, daemon=True)
        tp.start(); tm.start()
        env = dict(os.environ)
        env.update(G1_HOST_OFFLINE="1", G1_POOL_CONFIG_JSON=str(config), G1_RUN_DIR=str(receipts),
                   G1_BOUNDED_PROOF=str(V3 / "bounded_proof_exec.x86"),
                   G1_NO_PROOF_REFRESH_SECONDS="60", G1_REQUIRE_DISTINCT_PREPOW="1",
                   G1_MIN_NO_PROOF_DWELL_SECONDS="0", G1_SAME_HEIGHT_GRACE_SECONDS="0",
                   LUA_PATH=f"{ROOTFS}/usr/lib/lua/?.lua;{ROOTFS}/usr/lib/lua/?/init.lua",
                   LUA_CPATH=f"{ROOTFS}/usr/lib/lua/?.so",
                   LD_LIBRARY_PATH=f"{ROOTFS}/lib:{ROOTFS}/usr/lib")
        command = ["qemu-arm", "-L", str(RUNTIME), str(ROOTFS / "usr/bin/lua"),
                   str(HERE / "custom_mcu_host_async_samejob_v1.lua"), tty, str(reader),
                   str(HOST / "proof_gate_lane_agnostic.arm"), str(health), str(COUNT),
                   "40", str(relay), str(HOST / "bounded_reader.x86")]
        try:
            completed = subprocess.run(command, env=env, text=True, errors="replace",
                                       capture_output=True, timeout=45)
        finally:
            listener.close(); os.close(slave); os.close(master)
        tp.join(1); tm.join(1)
        assert not errors, errors
        events = [json.loads(line) for line in completed.stdout.splitlines() if line.strip()]
        assert completed.returncode == 0, (completed.returncode, completed.stderr, events[-15:])
        assert len(frames) == COUNT and len({f[242:250] for f in frames}) == COUNT
        proofs = [e for e in events if e["event"] == "proof_candidates"]
        assert len(proofs) == 1
        proof = proofs[0]
        assert proof["current_generation"] == COUNT
        assert proof["considered_work_count"] == 16, proof
        assert proof["alias_scan_count"] == COUNT, proof
        assert proof["matched_generations"] == [1, COUNT], proof
        assert proof["attribution_class"] == "unresolved", proof
        quarantine = [e for e in events if e["event"] == "result_quarantined"]
        assert len(quarantine) == 1 and quarantine[0]["reason"] == "ambiguous_generation"
        assert not submits and not [e for e in events if e["event"] == "pool_submit"]
        assert (receipts / "cmd05.frames").read_bytes() == ACK
        print(json.dumps(dict(status="pass", work_frames=COUNT,
                              native_window_frames=16, all_alias_frames=COUNT,
                              matched_generations=proof["matched_generations"],
                              quarantine=quarantine[0]["reason"], pool_submits=0), indent=2))


if __name__ == "__main__":
    main()
