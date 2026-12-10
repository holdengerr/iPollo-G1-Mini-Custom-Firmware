#!/usr/bin/env python3
"""Independently audit saved local UART frames and exact fake-pool request lines."""

from __future__ import annotations

from binascii import crc_hqx
from hashlib import sha256
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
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


def canonical_frame(kind: str, vector: dict) -> bytes:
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


SOURCE_PROOFS = (
    canonical_frame("result", VECTORS[1]),
    canonical_frame("result", VECTORS[0]),
)


def split_frames(raw: bytes, width: int, maximum: int) -> list[bytes]:
    if len(raw) % width or len(raw) // width > maximum:
        raise AssertionError("raw UART frame count or length invalid")
    frames = [raw[i : i + width] for i in range(0, len(raw), width)]
    for frame in frames:
        if frame[:2] != b"\xff\x55" or crc_hqx(frame[2:-2], 0) != int.from_bytes(
            frame[-2:], "big"
        ):
            raise AssertionError("raw UART frame CRC or sync invalid")
    return frames


def proof_parts(frame: bytes) -> tuple[int, list[int]]:
    nonce = int.from_bytes(frame[4:12], "big")
    edges = [int.from_bytes(frame[12 + 4 * i : 16 + 4 * i], "big") for i in range(42)]
    assert len(edges) == 42 and frame[180:184] == bytes.fromhex("15230000")
    return nonce, edges


def math_valid(work: bytes, frame: bytes) -> bool:
    nonce, edges = proof_parts(frame)
    return verify_cuckatoo32(
        materialize_g1_header(work[4:242], nonce.to_bytes(8, "big")), edges
    ).valid


def strict_json(raw: bytes) -> dict:
    def unique(pairs: list[tuple[str, object]]) -> dict:
        out: dict = {}
        for key, value in pairs:
            if key in out:
                raise AssertionError("duplicate JSON key in captured pool request")
            out[key] = value
        return out

    parsed = json.loads(raw, object_pairs_hook=unique)
    assert type(parsed) is dict
    return parsed


def main() -> None:
    if len(sys.argv) != 3 or sys.argv[1] not in ("positive", "wrong_work", "duplicate"):
        raise SystemExit("usage: audit_capture.py MODE RUN_DIRECTORY")
    mode, directory = sys.argv[1], Path(sys.argv[2]).resolve()
    expected_work_count = {"positive": 3, "wrong_work": 1, "duplicate": 2}[mode]
    expected_proof_count = {"positive": 2, "wrong_work": 1, "duplicate": 2}[mode]
    cmd00_bytes = (directory / "cmd00.frames").read_bytes()
    cmd04_bytes = (directory / "cmd04.frames").read_bytes()
    cmd05_bytes = (directory / f"{mode.upper()}.cmd05.frames").read_bytes()
    requests_bytes = (directory / "pool.requests.jsonl").read_bytes()
    responses_bytes = (directory / "pool.responses.jsonl").read_bytes()
    assert len(requests_bytes) <= 8 * 8192 and requests_bytes.endswith(b"\n")
    assert len(responses_bytes) <= 8 * 8192 and responses_bytes.endswith(b"\n")
    work = split_frames(cmd00_bytes, 260, 3)
    proofs = split_frames(cmd04_bytes, 186, 2)
    assert cmd05_bytes == bytes.fromhex("ff550500a5a5bb81") * len(proofs)
    assert len(work) == expected_work_count and len(proofs) == expected_proof_count
    assert all(frame[2:4] == bytes((0, 0)) for frame in work)
    assert all(frame[2:4] == bytes((4, 0)) for frame in proofs)
    work4 = canonical_frame("work", VECTORS[0])
    work3 = canonical_frame("work", VECTORS[1])
    assert [w[4:242] for w in work] == (
        [work4[4:242]] * min(2, len(work))
        + ([work3[4:242]] if mode == "positive" else [])
    )
    source_proof_indexes = (
        {"positive": (1, 0), "wrong_work": (0,), "duplicate": (1, 1)}
    )[mode]
    for result, index in zip(proofs, source_proof_indexes):
        original = SOURCE_PROOFS[index]
        assert result[4:180] == original[4:180], (
            "returned nonce or edges differ from archive"
        )
    raw_lines = requests_bytes.splitlines(keepends=True)
    assert len(raw_lines) <= 8 and all(
        line.endswith(b"\n") and len(line) <= 8192 for line in raw_lines
    )
    requests = [strict_json(line) for line in raw_lines]
    response_lines = responses_bytes.splitlines(keepends=True)
    assert len(response_lines) <= 8 and all(
        line.endswith(b"\n") and len(line) <= 8192 for line in response_lines
    )
    responses = [strict_json(line) for line in response_lines]
    methods = [request.get("method") for request in requests]
    assert methods == ["login", "getjobtemplate"] + ["submit"] * (
        2 if mode == "positive" else (1 if mode == "duplicate" else 0)
    )
    assert requests[0]["params"]["login"] == "offline-fixture"
    assert requests[0]["params"]["pass"] == "synthetic"
    assert requests[1]["params"] is None
    assert responses[0]["id"] == requests[0]["id"] and responses[0]["result"] == "ok"
    assert responses[1]["id"] == requests[1]["id"]
    submits = requests[2:]
    expected_pairs = (
        [(0, 0), (2, 1)]
        if mode == "positive"
        else ([(0, 0)] if mode == "duplicate" else [])
    )
    jobs = ((1001, 123, 1), (1002, 124, 1))
    first_job = responses[1]["result"]
    assert (first_job["job_id"], first_job["height"], first_job["difficulty"]) == jobs[
        0
    ]
    assert bytes.fromhex(first_job["pre_pow"]) == work4[4:242]
    if mode == "positive":
        assert len(responses) == 5 and responses[3]["method"] == "job"
        second_job = responses[3]["params"]
        assert (
            second_job["job_id"],
            second_job["height"],
            second_job["difficulty"],
        ) == jobs[1]
        assert bytes.fromhex(second_job["pre_pow"]) == work3[4:242]
        reply_indices = (2, 4)
    else:
        assert len(responses) == (3 if mode == "duplicate" else 2)
        reply_indices = (2,) if mode == "duplicate" else ()
    for submitted, reply_index in zip(submits, reply_indices):
        assert responses[reply_index]["id"] == submitted["id"]
        assert responses[reply_index]["result"] == "ok"
    audited = []
    for request, (work_index, proof_index) in zip(submits, expected_pairs):
        params = request["params"]
        job_index = 1 if work_index == 2 else 0
        job_id, height, difficulty = jobs[job_index]
        nonce, edges = proof_parts(proofs[proof_index])
        assert request["jsonrpc"] == "2.0" and request["method"] == "submit"
        assert set(params) == {"edge_bits", "nonce", "pow", "height", "job_id"}
        assert (
            params["job_id"] == job_id
            and params["height"] == height
            and params["edge_bits"] == 32
        )
        assert type(params["nonce"]) is int and params["nonce"] == nonce
        assert params["pow"] == edges and all(
            type(edge) is int for edge in params["pow"]
        )
        assert math_valid(work[work_index], proofs[proof_index]), (
            "submitted proof fails independent math"
        )
        audited.append(
            {
                "submit_id": request["id"],
                "job_id": job_id,
                "height": height,
                "difficulty_from_job": difficulty,
                "returned_nonce_hex": f"{nonce:016x}",
                "edge_count": len(edges),
                "edge_bytes_sha256": sha256(proofs[proof_index][12:180]).hexdigest(),
                "matched_cmd00_sha256": sha256(work[work_index]).hexdigest(),
            }
        )
    assert len(submits) == len(expected_pairs)
    assert len({entry["submit_id"] for entry in audited}) == len(audited)
    if mode == "wrong_work":
        assert math_valid(work3, proofs[0]) and not math_valid(work[0], proofs[0])
    if mode == "duplicate":
        assert proofs[0][4:180] == proofs[1][4:180]
        assert math_valid(work[0], proofs[0]) and math_valid(work[1], proofs[1])
    summary = json.loads((directory / f"{mode.upper()}_RESULT.json").read_text())
    assert summary["raw_capture_sha256"] == {
        "pool.requests.jsonl": sha256(requests_bytes).hexdigest(),
        "pool.responses.jsonl": sha256(responses_bytes).hexdigest(),
        "cmd00.frames": sha256(cmd00_bytes).hexdigest(),
        "cmd04.frames": sha256(cmd04_bytes).hexdigest(),
    }
    assert summary["raw_capture_counts"] == {
        "pool_requests": len(raw_lines),
        "pool_responses": len(response_lines),
        "cmd00": len(work),
        "cmd04": len(proofs),
    }
    events = [
        json.loads(line)
        for line in (directory / f"{mode.upper()}.events.jsonl")
        .read_text()
        .splitlines()
    ]
    dispatch = [event for event in events if event.get("event") == "work_dispatch"]
    pool_submit = [event for event in events if event.get("event") == "pool_submit"]
    assert len(dispatch) == len(work) and len(pool_submit) == len(submits)
    for index, event in enumerate(dispatch):
        job_index = 1 if index == 2 else 0
        job_id, height, difficulty = jobs[job_index]
        assert event["pool_job_id"] == job_id and event["height"] == height
        assert event["difficulty"] == str(difficulty)
        assert event["cmd00_sha256"] == sha256(work[index]).hexdigest()
    for event, submitted in zip(pool_submit, audited):
        assert event["pool_job_id"] == submitted["job_id"]
        assert event["height"] == submitted["height"]
        assert event["difficulty"] == str(submitted["difficulty_from_job"])
        assert event["nonce_hex"] == submitted["returned_nonce_hex"]
    output = {
        "mode": mode,
        "scope": "local fake pool only",
        "submitted_count": len(audited),
        "work_count": len(work),
        "result_count": len(proofs),
        "pool_request_count": len(raw_lines),
        "pool_response_count": len(response_lines),
        "difficulty_in_submit_json": False,
        "submissions": audited,
        "pool_requests_sha256": sha256(requests_bytes).hexdigest(),
        "pool_responses_sha256": sha256(responses_bytes).hexdigest(),
        "cmd00_sha256": sha256(cmd00_bytes).hexdigest(),
        "cmd04_sha256": sha256(cmd04_bytes).hexdigest(),
        "cmd05_sha256": sha256(cmd05_bytes).hexdigest(),
    }
    (directory / "AUDIT_RESULT.json").write_text(json.dumps(output, indent=2) + "\n")
    print(f"AUDIT_PASS {mode} submissions={len(audited)}")


if __name__ == "__main__":
    main()
