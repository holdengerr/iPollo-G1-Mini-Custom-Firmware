#!/usr/bin/env python3
"""Current long-run host against local UART/pool with archived valid Grin proofs."""

from __future__ import annotations

from binascii import crc_hqx
from hashlib import sha256
from pathlib import Path
import json
import os
import pty
import select
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
CONTINUOUS = HERE.parent
HOST_SOURCE = (
    CONTINUOUS / "stale-reply-aggregate-cap-v1/custom_mcu_host_stale_cap_v1.lua"
)
HOST_SHA = "31006aa3bfb772522ab768c9502029856d4e0296832b14bab2c5f2c1f1cf86dd"
CHECKER = REPO / "tools/measurement/hour_v3_lib/proof.py"
assert (
    sha256(CHECKER.read_bytes().replace(b"\r\n", b"\n")).hexdigest()
    == "c75312c2e49a92c2982e7be5913eaceef717a63933a11b684a9a7ab6e4a4387a"
)
sys.path.insert(0, str(REPO / "tools/measurement"))
from hour_v3_lib.proof import materialize_g1_header, verify_cuckatoo32  # noqa: E402

VECTORS_FILE = HERE / "vectors.json"
assert (
    sha256(VECTORS_FILE.read_bytes()).hexdigest()
    == "adf4efab9633117dc5e55056f82aae6433fd1f92692b2ce24adef0c43a55cb04"
)
VECTORS = json.loads(VECTORS_FILE.read_text())["vectors"]
assert [v["name"] for v in VECTORS] == ["a", "b"]
if len(sys.argv) != 3 or sys.argv[1] not in ("positive", "wrong_work", "duplicate"):
    raise SystemExit(
        "usage: test_full_host.py positive|wrong_work|duplicate FRESH_OUTPUT_DIR"
    )
MODE = sys.argv[1]
OUTPUT = Path(sys.argv[2]).resolve()
if OUTPUT.exists():
    raise SystemExit("output directory must be fresh")
OUTPUT.mkdir(mode=0o700, parents=True)
COUNT = 3 if MODE == "positive" else (2 if MODE == "duplicate" else 1)
EPOCH = "3" * 32
POOL_EPOCH = 2
A4 = bytes.fromhex("ff550200a4a4c9bc")
REPLY = bytes.fromhex("ff550300a4a4bf08")
ACK = bytes.fromhex("ff550500a5a5bb81")


def archived_frame(kind: str, vector: dict) -> bytes:
    if kind == "work":
        body = (
            bytes((0, 0))
            + bytes.fromhex(vector["pre_pow_hex"])
            + bytes.fromhex("0000100000000000")
            + bytes.fromhex("0000000000000001")
        )
    else:
        body = (
            bytes((4, 0))
            + bytes.fromhex(vector["nonce_hex"])
            + b"".join(int(n).to_bytes(4, "big") for n in vector["edges"])
            + bytes.fromhex("15230000")
        )
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


WORK4, WORK3 = (archived_frame("work", v) for v in VECTORS)
RESULTS = archived_frame("result", VECTORS[1]) + archived_frame("result", VECTORS[0])


def build_tool(output: Path, sources: list[Path]) -> Path:
    subprocess.run(
        [
            "gcc",
            "-O2",
            "-std=c11",
            "-Wall",
            "-Wextra",
            "-Werror",
            *map(str, sources),
            "-o",
            str(output),
        ],
        check=True,
        capture_output=True,
        timeout=30,
    )
    return output


def write_executable(path: Path, source: str) -> Path:
    path.write_text(source)
    path.chmod(0o700)
    return path


def prepare_tools(folder: Path) -> dict[str, Path]:
    proof = build_tool(
        folder / "proof_gate",
        [CONTINUOUS / "proof_gate.c", CONTINUOUS / "proof_math_lane_agnostic.c"],
    )
    relay = build_tool(folder / "relay", [CONTINUOUS / "tcp_relay_hour_compact.c"])
    bounded_reader = build_tool(
        folder / "bounded_reader", [CONTINUOUS / "bounded_reader.c"]
    )
    ledger_dir = CONTINUOUS / "known-stale-reply-v1"
    ledger = build_tool(
        folder / "ledger",
        [ledger_dir / "epoch_segmented_observe.c", ledger_dir / "sha256.c"],
    )
    supervisor = write_executable(
        folder / "ledger_supervisor",
        r"""#!/usr/bin/env python3
import subprocess, sys
try:
    timeout, maximum = int(sys.argv[1]), int(sys.argv[2])
    result = subprocess.run(sys.argv[3:], capture_output=True, timeout=timeout / 1000)
    if len(result.stdout) > maximum: raise RuntimeError("output")
    sys.stdout.buffer.write(result.stdout)
    if result.returncode: raise RuntimeError("native")
except Exception:
    sys.stderr.write("ledger_supervisor=failure\n")
    sys.exit(1)
""",
    )
    bounded_proof = write_executable(
        folder / "bounded_proof",
        """#!/usr/bin/env python3
import subprocess, sys
try:
    result = subprocess.run(sys.argv[2:], timeout=int(sys.argv[1]) / 1000)
    sys.exit(result.returncode)
except subprocess.TimeoutExpired:
    sys.exit(124)
""",
    )
    src = HOST_SOURCE.read_bytes()
    assert sha256(src).hexdigest() == HOST_SHA
    patches = {
        b"b59a1be6202f4005e42a41e1e235012c35a3be6363ae395b5c6584c674d1a883": sha256(
            ledger.read_bytes()
        )
        .hexdigest()
        .encode(),
        b"7b56f1532889247d5e63acb55e1bf5928f4811a35a1c34a0391fd0251436dfef": sha256(
            supervisor.read_bytes()
        )
        .hexdigest()
        .encode(),
    }
    for old, new in patches.items():
        assert src.count(old) == 1
        src = src.replace(old, new)
    host = folder / "host_test_only.lua"
    host.write_bytes(src)
    return {
        "proof": proof,
        "relay": relay,
        "bounded_reader": bounded_reader,
        "ledger": ledger,
        "supervisor": supervisor,
        "bounded_proof": bounded_proof,
        "host": host,
    }


def read_exact(fd: int, count: int, deadline_s: float = 20) -> bytes:
    import select

    end = time.monotonic() + deadline_s
    data = bytearray()
    while len(data) < count:
        remain = end - time.monotonic()
        if remain <= 0:
            raise TimeoutError(f"wanted {count} bytes, got {len(data)}")
        ready, _, _ = select.select([fd], [], [], remain)
        if ready:
            data.extend(os.read(fd, count - len(data)))
    return bytes(data)


def frame(cmd: int, payload: bytes) -> bytes:
    body = bytes([cmd, 0]) + payload
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


def proof_frame(index: int) -> bytes:
    original = RESULTS[index * 186 : (index + 1) * 186]
    if len(original) != 186:
        raise RuntimeError("archived result frame is incomplete")
    body = original[2:180] + bytes.fromhex("15230000")
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


def independent_math(prepow: bytes, result: bytes):
    nonce = result[4:12]
    edges = [int.from_bytes(result[12 + i * 4 : 16 + i * 4], "big") for i in range(42)]
    return verify_cuckatoo32(materialize_g1_header(prepow, nonce), edges)


def main() -> None:
    if (
        not independent_math(WORK4[4:242], proof_frame(1)).valid
        or not independent_math(WORK3[4:242], proof_frame(0)).valid
        or independent_math(WORK4[4:242], proof_frame(0)).valid
        or independent_math(WORK3[4:242], proof_frame(1)).valid
    ):
        raise RuntimeError("two distinct proof identities do not match fixture premise")
    rootfs = Path(os.environ["G1_TEST_ARM_ROOTFS"])
    sysroot = Path(os.environ["G1_TEST_ARM_SYSROOT"])
    lua = rootfs / "usr/bin/lua"
    assert lua.is_file() and sysroot.is_dir()
    with tempfile.TemporaryDirectory(prefix="g1-journal-prompt-") as temp:
        folder = Path(temp)
        tools = prepare_tools(folder)
        ledger = tools["ledger"]
        supervisor = tools["supervisor"]
        host = tools["host"]
        journal = folder / "journal"
        journal.mkdir(mode=0o700)
        boot = Path("/proc/sys/kernel/random/boot_id").read_text().strip()
        boot_sha = sha256(boot.encode()).hexdigest()
        subprocess.run(
            [
                str(ledger),
                str(journal),
                "provision",
                "0" * 32,
                "89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840",
                boot_sha,
                "1",
            ],
            check=True,
            capture_output=True,
        )
        receipts = folder / "receipts"
        receipts.mkdir(mode=0o700)
        marker = folder / "marker"
        marker.write_text("5f3eb671")
        health = folder / "health.sh"
        health.write_text("#!/bin/sh\nexit 0\n")
        reader = folder / "witness.sh"
        reader.write_text(
            f"#!/bin/sh\nv=$(cat '{marker}')\n"
            "printf 'witness_read_value register=0x4f000208 value=0x%s\\n' \"$v\"\n"
        )
        relay = tools["relay"]
        proof = tools["proof"]
        for path in (health, reader):
            path.chmod(0o700)
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        config = folder / "pool.json"
        config.write_text(
            json.dumps(
                {
                    "url": f"stratum+tcp://localhost:{listener.getsockname()[1]}",
                    "user": "offline-fixture",
                    "password": "synthetic",
                }
            )
        )
        master, slave = pty.openpty()
        tty = os.ttyname(slave)
        jobs = [
            {
                "job_id": 1001,
                "height": 123,
                "difficulty": 1,
                "pre_pow": WORK4[4:242].hex(),
            },
            {
                "job_id": 1002,
                "height": 124,
                "difficulty": 1,
                "pre_pow": WORK3[4:242].hex(),
            },
        ]
        errors: list[str] = []
        proofs: list[int] = []
        acks: list[int] = []
        pool_replies: list[int] = []
        pending_during_submit: list[int] = []
        raw_pool_requests: list[bytes] = []
        raw_pool_responses: list[bytes] = []
        raw_cmd00: list[bytes] = []
        raw_cmd04: list[bytes] = []
        pool_done = threading.Event()
        renewal_accepted = threading.Event()

        def pool() -> None:
            try:
                conn, _ = listener.accept()
                with conn, conn.makefile("rwb", buffering=0) as stream:

                    def pool_send(line: bytes) -> None:
                        if len(line) > 8192 or len(raw_pool_responses) >= 8:
                            raise RuntimeError(
                                "local pool response capture bound exceeded"
                            )
                        raw_pool_responses.append(line)
                        stream.write(line)

                    while not pool_done.is_set():
                        ready, _, _ = select.select([conn], [], [], 0.05)
                        if not ready:
                            continue
                        line = stream.readline()
                        if not line:
                            break
                        if len(line) > 8192 or len(raw_pool_requests) >= 8:
                            raise RuntimeError(
                                "local pool request capture bound exceeded"
                            )
                        raw_pool_requests.append(line)
                        request = json.loads(line)
                        method = request.get("method")
                        if method == "login":
                            pool_send(
                                json.dumps(
                                    {"id": request["id"], "result": "ok", "error": None}
                                ).encode()
                                + b"\n"
                            )
                        elif method == "getjobtemplate":
                            pool_send(
                                json.dumps(
                                    {
                                        "id": request["id"],
                                        "result": jobs[0],
                                        "error": None,
                                    }
                                ).encode()
                                + b"\n"
                            )
                        elif method == "submit":
                            ledger_status = subprocess.run(
                                [str(ledger), str(journal), "status"],
                                capture_output=True,
                                text=True,
                                check=True,
                            ).stdout
                            pending_during_submit.append(
                                int(ledger_status.split("pending=")[1].split()[0])
                            )
                            expected = 1 if not pool_replies else 3
                            params = request["params"]
                            exact_job = jobs[0 if expected == 1 else 1]
                            assert params["job_id"] == exact_job["job_id"], (
                                expected,
                                request,
                            )
                            assert (
                                params["height"] == exact_job["height"]
                                and params["edge_bits"] == 32
                            )
                            assert len(params["pow"]) == 42
                            nonce = int(params["nonce"]).to_bytes(8, "big")
                            math = verify_cuckatoo32(
                                materialize_g1_header(
                                    bytes.fromhex(exact_job["pre_pow"]), nonce
                                ),
                                params["pow"],
                            )
                            if not math.valid:
                                raise RuntimeError(
                                    f"fake pool proof math failed: {math.reason}"
                                )
                            pool_replies.append(expected)
                            pool_send(
                                json.dumps(
                                    {"id": request["id"], "result": "ok", "error": None}
                                ).encode()
                                + b"\n"
                            )
                            if expected == 1 and MODE == "positive":
                                if not renewal_accepted.wait(8):
                                    raise RuntimeError("renewal was not accepted")
                                pool_send(
                                    json.dumps(
                                        {"method": "job", "params": jobs[1]}
                                    ).encode()
                                    + b"\n"
                                )
            except Exception as exc:
                errors.append(f"pool: {exc!r}")

        def mcu() -> None:
            try:
                initial = read_exact(master, 8)
                if initial != A4:
                    raise RuntimeError("unexpected A4 request")
                os.write(master, REPLY)
                marker.write_text("4dc10001")
                for i in range(1, COUNT + 1):
                    work = read_exact(master, 260, 60)
                    if len(raw_cmd00) >= 3:
                        raise RuntimeError("CMD00 capture bound exceeded")
                    raw_cmd00.append(work)
                    assert work[4:242] == bytes.fromhex(
                        jobs[0 if i <= 2 else 1]["pre_pow"]
                    ), i
                    assert crc_hqx(work[2:-2], 0) == int.from_bytes(work[-2:], "big"), i
                    os.write(master, frame(3, bytes.fromhex("1523")))
                    os.write(master, frame(1, bytes.fromhex("a1a1")))
                    if i == 3:
                        marker.write_text("4dc20003")
                    if i == 2 and MODE == "positive":
                        renewal_accepted.set()
                    else:
                        result_frame = proof_frame(
                            0
                            if MODE == "wrong_work"
                            else (1 if MODE == "duplicate" or i == 1 else 0)
                        )
                        if len(raw_cmd04) >= 2:
                            raise RuntimeError("CMD04 capture bound exceeded")
                        raw_cmd04.append(result_frame)
                        os.write(master, result_frame)
                        proof_ack = read_exact(master, 8, 60)
                        if proof_ack != ACK:
                            raise RuntimeError(
                                f"unexpected CMD05 ACK at generation {i}"
                            )
                        proofs.append(i)
                        acks.append(i)
                        marker.write_text(f"{0x4DC10000 + i + 1:08x}")
            except Exception as exc:
                errors.append(f"mcu: {exc!r}")

        tp = threading.Thread(target=pool, daemon=True)
        tm = threading.Thread(target=mcu, daemon=True)
        tp.start()
        tm.start()
        env = dict(os.environ)
        env.update(
            G1_HOST_OFFLINE="1",
            G1_POOL_CONFIG_JSON=str(config),
            G1_RUN_DIR=str(receipts),
            G1_EPOCH_LEDGER_HELPER=str(ledger),
            G1_EPOCH_LEDGER_SUPERVISOR=str(supervisor),
            G1_EPOCH_LEDGER_PATH=str(journal),
            G1_EPOCH_ID=EPOCH,
            G1_EPOCH_IMAGE_SHA256="89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840",
            G1_EPOCH_POOL_GENERATION=str(POOL_EPOCH),
            G1_BOUNDED_PROOF=str(tools["bounded_proof"]),
            G1_NO_PROOF_REFRESH_SECONDS="60",
            G1_REQUIRE_DISTINCT_PREPOW="1",
            G1_MIN_NO_PROOF_DWELL_SECONDS="20",
            G1_PROMPT_HEIGHT_MIN_INTERVAL_SECONDS="1",
            G1_PROMPT_HEIGHT_MAX_PER_MINUTE="8",
            LUA_PATH=f"{rootfs}/usr/lib/lua/?.lua;{rootfs}/usr/lib/lua/?/init.lua",
            LUA_CPATH=f"{rootfs}/usr/lib/lua/?.so",
            LD_LIBRARY_PATH=f"{rootfs}/lib:{rootfs}/usr/lib",
        )
        command = [
            "qemu-arm",
            "-L",
            str(sysroot),
            str(lua),
            str(host),
            tty,
            str(reader),
            str(proof),
            str(health),
            str(COUNT),
            "20",
            str(relay),
            str(tools["bounded_reader"]),
        ]
        try:
            result = subprocess.run(
                command, env=env, capture_output=True, text=True, timeout=30
            )
        finally:
            pool_done.set()
            listener.close()
            os.close(slave)
            os.close(master)
        tp.join(1)
        tm.join(1)
        captured = {
            "pool.requests.jsonl": b"".join(raw_pool_requests),
            "pool.responses.jsonl": b"".join(raw_pool_responses),
            "cmd00.frames": b"".join(raw_cmd00),
            "cmd04.frames": b"".join(raw_cmd04),
        }
        for name, data in captured.items():
            (OUTPUT / name).write_bytes(data)
        events = [
            json.loads(line) for line in result.stdout.splitlines() if line.strip()
        ]
        dispatch = [e["generation_id"] for e in events if e["event"] == "work_dispatch"]
        accepted = [e["generation_id"] for e in events if e["event"] == "work_accepted"]
        submits = [e["generation_id"] for e in events if e["event"] == "pool_submit"]
        responses = [
            e["generation_id"]
            for e in events
            if e["event"] == "pool_response" and e["pool_accepted"]
        ]
        reasons = [e["reason"] for e in events if e["event"] == "work_dispatch"]
        quarantine = [e["reason"] for e in events if e["event"] == "result_quarantined"]
        summary = {
            "fixture": "repo-native-local-PTY-pool-archived-math-proof",
            "host_source_sha256": HOST_SHA,
            "test_host_sha256": sha256(host.read_bytes()).hexdigest(),
            "mode": MODE,
            "dispatch_reasons": reasons,
            "quarantine": quarantine,
            "native_exit": result.returncode,
            "dispatch_count": len(dispatch),
            "work_accept_count": len(accepted),
            "proof_count": len(proofs),
            "ack_count": len(acks),
            "pool_submit_count": len(submits),
            "pool_accepted_count": len(responses),
            "pool_reply_count": len(pool_replies),
            "event_stdout_bytes": len(result.stdout.encode()),
            "receipt_directory_bytes": sum(
                f.stat().st_size for f in receipts.rglob("*") if f.is_file()
            ),
            "errors": errors,
            "stderr_tail": result.stderr[-2000:],
            "pending_during_submit": pending_during_submit,
            "submit_ids": [
                e["submit_id"] for e in events if e["event"] == "pool_submit"
            ],
            "response_ids": [
                e["submit_id"] for e in events if e["event"] == "pool_response"
            ],
            "event_sha256": sha256(result.stdout.encode()).hexdigest(),
            "raw_capture_sha256": {
                name: sha256(data).hexdigest() for name, data in captured.items()
            },
            "raw_capture_counts": {
                "pool_requests": len(raw_pool_requests),
                "pool_responses": len(raw_pool_responses),
                "cmd00": len(raw_cmd00),
                "cmd04": len(raw_cmd04),
            },
        }
        summary["epoch_id"] = EPOCH
        summary["pool_epoch"] = POOL_EPOCH
        summary["journal_status"] = subprocess.run(
            [str(ledger), str(journal), "status"], capture_output=True, text=True
        ).stdout.strip()
        final_arm = [e for e in events if e["event"] == "final_window_arm_observed"]
        committed = [
            e for e in events if e["event"] == "final_arm_observation_committed"
        ]
        summary["final_window_arm"] = final_arm
        summary["final_arm_observation_committed"] = committed
        receipt = MODE.upper()
        (OUTPUT / f"{receipt}_RESULT.json").write_text(
            json.dumps(summary, indent=2) + "\n"
        )
        (OUTPUT / f"{receipt}_LOG.txt").write_text(result.stderr[-5000:] + "\n")
        (OUTPUT / f"{receipt}.events.jsonl").write_text(result.stdout)
        shutil.copytree(journal, OUTPUT / f"{receipt}.journal", dirs_exist_ok=True)
        (OUTPUT / f"{receipt}.cmd05.frames").write_bytes(
            (receipts / "cmd05.frames").read_bytes()
        )
        expected = list(range(1, COUNT + 1))
        assert result.returncode == 0, summary
        assert (
            len(final_arm) == 1
            and final_arm[0]["completed_generation"] == COUNT
            and final_arm[0]["arm_generation"] == COUNT + 1
        ), summary
        assert len(committed) == 1 and committed[0]["arm_generation"] == COUNT + 1, (
            summary
        )
        assert summary["journal_status"].endswith(f"arm_observed={COUNT + 1}"), summary
        assert dispatch == accepted == expected and proofs == acks, summary
        assert not errors, summary
        names = [e["event"] for e in events]
        ack_positions = [i for i, n in enumerate(names) if n == "cmd05_enqueued"]
        submit_positions = [i for i, n in enumerate(names) if n == "pool_submit"]
        response_positions = [i for i, n in enumerate(names) if n == "pool_response"]
        observe_position = names.index("final_arm_observation_committed")
        assert len(ack_positions) == len(proofs) and len(submit_positions) == len(
            responses
        )
        assert all(
            a < s < r < observe_position
            for a, s, r in zip(ack_positions, submit_positions, response_positions)
        )
        if MODE == "wrong_work":
            assert reasons == ["initial_or_post_result"], summary
            assert quarantine == ["no_exact_match"], summary
            assert submits == responses == pool_replies == [], summary
            assert pending_during_submit == [] and summary["submit_ids"] == [], summary
        elif MODE == "duplicate":
            assert reasons == [
                "initial_or_post_result",
                "same_job_seed_after_result",
            ], summary
            assert quarantine == ["duplicate_result"], summary
            assert submits == responses == pool_replies == [1], summary
            assert summary["submit_ids"] == ["1000"] and pending_during_submit == [1], (
                summary
            )
        else:
            assert reasons == [
                "initial_or_post_result",
                "same_job_seed_after_result",
                "new_height_prompt",
            ], summary
            assert quarantine == [] and submits == responses == pool_replies == [
                1,
                3,
            ], summary
            assert summary["submit_ids"] == [
                "1000",
                "1001",
            ] and pending_during_submit == [1, 1], summary
            dispatch_events = [e for e in events if e["event"] == "work_dispatch"]
            gap = (
                dispatch_events[2]["monotonic_ns"] - dispatch_events[1]["monotonic_ns"]
            )
            assert 1_000_000_000 <= gap < 20_000_000_000, gap
            assert (
                dispatch_events[2]["height"] == 124
                and dispatch_events[2]["pool_job_id"] == 1002
            )
        print(f"PASS: journaled {MODE} host completed {COUNT} work generations")
        print(json.dumps(summary, sort_keys=True))


if __name__ == "__main__":
    main()
