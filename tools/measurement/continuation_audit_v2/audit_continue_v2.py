"""Independent offline audit for tentative CMD00 / committed CMD01 continuation receipts.

Usage: python audit_continue_v2.py RECEIPTS_DIR EVENTS.jsonl
The exact project-owned proof and wire modules are bundled beside this file.
Never contacts hardware.
"""
from __future__ import annotations

from collections import Counter
from binascii import crc_hqx
from decimal import Decimal
from hashlib import sha256
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
if not (HERE / "hour_v3_lib/proof.py").is_file() or not (HERE / "hour_v3_lib/wire.py").is_file():
    raise RuntimeError("continuation auditor v2 requires its adjacent pinned hour_v3_lib")
sys.path.insert(0, str(HERE))
from hour_v3_lib.proof import materialize_g1_header, verify_cuckatoo32  # noqa: E402
from hour_v3_lib.wire import parse_result, parse_work  # noqa: E402

ACK = bytes.fromhex("ff550500a5a5bb81")


def need(condition: bool, message: str) -> None:
    if not condition:
        raise ValueError(message)


def packed(path: Path, size: int) -> list[bytes]:
    raw = path.read_bytes() if path.exists() else b""
    need(len(raw) % size == 0, f"{path.name}: incomplete packed frame")
    return [raw[i:i + size] for i in range(0, len(raw), size)]


def audit(receipts: Path, events: Path) -> dict:
    rows = [json.loads(line) for line in events.read_text().splitlines() if line.startswith("{")]
    by = lambda name: [row for row in rows if row.get("event") == name]
    raw_works = packed(receipts / "cmd00.frames", 260)
    raw_cmd01 = packed(receipts / "cmd01.frames", 8)
    raw_results = packed(receipts / "cmd04.frames", 186)
    raw_acks = packed(receipts / "cmd05.frames", 8)
    works = [parse_work(x) for x in raw_works]
    results = [parse_result(x) for x in raw_results]
    attempts = by("work_attempt")
    accepted = by("work_accepted")
    busy = by("work_busy")
    need(len(works) == len(attempts), "CMD00 attempts do not match packed frames")
    need(len(raw_cmd01) == len(accepted) + len(busy), "CMD01 acceptance/BUSY count mismatch")
    for i, (work, event) in enumerate(zip(works, attempts), 1):
        need(event["attempt_id"] == i and event["cmd00_sha256"] == work.sha256,
             f"CMD00 attempt {i} hash/id mismatch")
        need(event["seed_hex"] == work.seed.hex(), f"CMD00 attempt {i} seed mismatch")
    committed: dict[int, tuple] = {}
    seen_attempts: set[int] = set()
    cmd01_events = [r for r in rows if r.get("event") in ("work_accepted", "work_busy")]
    for raw, event in zip(raw_cmd01, cmd01_events):
        need(raw[:4] == bytes.fromhex("ff550100"), "invalid CMD01 command/node")
        need(crc_hqx(raw[2:-2], 0) == int.from_bytes(raw[-2:], "big"),
             "CMD01 CRC mismatch")
        need(event["raw_frame_hex"] == raw.hex(), "CMD01 raw/event mismatch")
        ident = int(event["attempt_id"])
        need(1 <= ident <= len(works) and ident not in seen_attempts, "CMD01 orphan/repeated attempt")
        seen_attempts.add(ident)
        if event["event"] == "work_accepted":
            need(raw[4:6] == b"\xa1\xa1", "accepted event is not a1a1")
            gen = int(event["generation_id"])
            need(gen == len(committed) + 1 and event["cmd00_sha256"] == works[ident - 1].sha256,
                 "committed generation sequence/hash mismatch")
            committed[gen] = (works[ident - 1], event)
        else:
            need(raw[4:6] == b"\xb2\xb2", "BUSY event is not b2b2")
            need(int(event["candidate_generation"]) == len(committed) + 1,
                 "BUSY attempt advanced a committed generation")
    need(len(seen_attempts) == len(works), "CMD00 without CMD01 disposition")
    need(len(raw_results) == len(raw_acks) == len(by("cmd05_enqueued")) ==
         len(by("result_acked")) == len(by("proof_candidates")), "CMD04/ACK/event count mismatch")
    need(all(ack == ACK for ack in raw_acks), "nonexact CMD05 ACK")
    uart = (receipts / "uart.rx.raw").read_bytes()
    cursor = 0
    # Reconstruct the UART order and the set of accepted generations *at each
    # result*, never against a later final work table. This catches premature
    # attribution to a tentative or future CMD00.
    chronological_committed: set[int] = set()
    proof_snapshots: list[set[int]] = []
    cmd01_index = 0; result_index = 0
    for row in rows:
        kind = row.get("event")
        if kind in ("work_accepted", "work_busy"):
            raw = raw_cmd01[cmd01_index]; cmd01_index += 1
            pos = uart.find(raw, cursor)
            need(pos >= 0, "CMD01 missing or out of UART order")
            cursor = pos + len(raw)
            if kind == "work_accepted": chronological_committed.add(int(row["generation_id"]))
        elif kind == "proof_candidates":
            raw = raw_results[result_index]; result_index += 1
            pos = uart.find(raw, cursor)
            need(pos >= 0, "CMD04 missing or out of UART order")
            cursor = pos + len(raw)
            proof_snapshots.append(set(chronological_committed))
    need(cmd01_index == len(raw_cmd01) and result_index == len(raw_results),
         "UART chronology does not cover all frames")
    cursor = 0
    outcomes = []
    proof_events = by("proof_candidates")
    ack_events = by("cmd05_enqueued")
    ordinal_events = by("result_acked")
    submit_events = by("pool_submit")
    quarantine_events = by("result_quarantined")
    observed_ordinals: dict[int, int] = {}
    valid_by_generation: dict[int, list[tuple[int, str, int]]] = {}
    same_work_second_proofs: list[dict] = []
    for i, (raw, result, proof, ack, ordinal_event) in enumerate(
            zip(raw_results, results, proof_events, ack_events, ordinal_events), 1):
        pos = uart.find(raw, cursor)
        need(pos >= 0, f"CMD04 {i} absent from raw UART")
        cursor = pos + len(raw)
        need(ack["raw_frame_hex"] == ACK.hex(), f"CMD04 {i} ACK event differs")
        need(int(ack["monotonic_ns"]) <= int(proof["monotonic_ns"]), "ACK not before validation")
        need(proof["cmd04_sha256"] == result.sha256, "CMD04 proof hash mismatch")
        gen_now = int(proof["current_generation"])
        observed_ordinals[gen_now] = observed_ordinals.get(gen_now, 0) + 1
        need(observed_ordinals[gen_now] <= 4 and
             int(ordinal_event["generation_id"]) == gen_now and
             int(ordinal_event["result_ordinal"]) == observed_ordinals[gen_now] and
             ordinal_event["cmd04_sha256"] == result.sha256,
             "same-work result ordinal/ACK order mismatch")
        need(int(ack["monotonic_ns"]) <= int(ordinal_event["monotonic_ns"]),
             "result ordinal preceded exact ACK enqueue")
        matches = []
        lane = (result.nonce[2] >> 4) & 3
        for gen in sorted(proof_snapshots[i - 1]):
            work, _ = committed[gen]
            work_lane = (work.seed[2] >> 4) & 3
            if work_lane == lane and verify_cuckatoo32(
                    materialize_g1_header(work.prepow, result.nonce), result.edges).valid:
                matches.append(gen)
        need(set(proof["matched_generations"]) == set(matches),
             f"host exact-work match set differs for CMD04 {i}")
        need(proof_snapshots[i - 1] and
             int(proof["current_generation"]) == max(proof_snapshots[i - 1]),
             "host current generation is not latest committed before proof")
        signature = sha256(raw[4:180]).hexdigest()
        if matches == [gen_now]:
            previous = valid_by_generation.setdefault(gen_now, [])
            if previous and all(signature != old[1] for old in previous):
                first_ordinal, first_signature, first_ack_ns = previous[0]
                need(first_ack_ns <= int(proof["monotonic_ns"]),
                     "second same-work proof preceded first ACK")
                same_work_second_proofs.append({
                    "generation": gen_now, "first_ordinal": first_ordinal,
                    "second_ordinal": observed_ordinals[gen_now],
                    "first_signature": first_signature, "second_signature": signature,
                    "first_ack_enqueued_ns": first_ack_ns,
                    "second_proof_event_ns": int(proof["monotonic_ns"])})
            previous.append((observed_ordinals[gen_now], signature, int(ack["monotonic_ns"])))
        outcomes.append({"index": i, "independent_matches": matches,
                         "host_matches": proof["matched_generations"],
                         "cmd04_sha256": result.sha256,
                         "nonce_hex": result.nonce.hex(),
                         "proof_sha256": sha256(raw[12:180]).hexdigest(),
                         "proof_signature": sha256(raw[4:180]).hexdigest()})
    # Pool responses are the only accepted-work evidence. They must bind a
    # recorded submit and a committed exact generation; BUSY attempts are excluded.
    submits = {str(e["submit_id"]): e for e in submit_events}
    need(len(submits) == len(submit_events), "duplicate submit ID")
    response_ids = set(); accepted_weight = Decimal(0)
    for response in by("pool_response"):
        ident = str(response["submit_id"])
        need(ident in submits and ident not in response_ids, "orphan/duplicate pool response")
        response_ids.add(ident)
        submit = submits[ident]
        for field in ("generation_id", "pool_generation", "pool_job_id", "height", "difficulty",
                      "cmd00_sha256", "cmd04_sha256", "nonce_hex", "proof_sha256", "proof_signature"):
            need(response.get(field) == submit.get(field), f"pool response {field} mismatch")
        gen = int(submit["generation_id"])
        need(gen in committed and submit["cmd00_sha256"] == committed[gen][0].sha256,
             "pool submission does not reference committed CMD00")
        committed_event = committed[gen][1]
        for field in ("pool_generation", "pool_job_id", "height", "difficulty"):
            need(submit.get(field) == committed_event.get(field),
                 f"pool submit {field} differs from committed work")
        need(any(p["independent_matches"] == [gen] and
                 p["cmd04_sha256"] == submit["cmd04_sha256"] and
                 p["nonce_hex"] == submit["nonce_hex"] and
                 p["proof_sha256"] == submit["proof_sha256"] and
                 p["proof_signature"] == submit["proof_signature"]
                 for p in outcomes), "pool submission lacks independent exact proof")
        if response["pool_accepted"]:
            accepted_weight += Decimal(str(response["difficulty"]))
    unobserved_ids = {str(e["submit_id"]) for e in by("pool_response_unobserved")}
    need(unobserved_ids <= set(submits) and not (unobserved_ids & response_ids),
         "invalid unobserved pool response identity")
    starts = by("run_start"); window_ends = by("work_window_end"); ends = by("run_end")
    need(len(starts) == len(window_ends) == len(ends) == 1,
         "missing or repeated run/window boundary")
    start_ns = int(starts[0]["monotonic_ns"])
    window_end_ns = int(window_ends[0]["monotonic_ns"])
    closeout_ns = int(ends[0]["monotonic_ns"])
    need(start_ns < window_end_ns <= closeout_ns and
         int(ends[0]["work_window_end_ns"]) == window_end_ns,
         "host window and closeout ordering invalid")
    credited = sum((Decimal(str(e["difficulty"])) for e in by("pool_response")
                    if e["pool_accepted"] and
                    start_ns <= int(e["response_monotonic_ns"]) <= window_end_ns), Decimal(0))
    per_hour = credited * Decimal(3_600_000_000_000) / Decimal(window_end_ns - start_ns)
    return {"schema": "g1mini-continuation-independent-audit-v1",
            "cmd00_attempts": len(works), "committed_generations": len(committed),
            "busy_attempts": len(busy), "cmd04": len(results), "exact_ack": len(raw_acks),
            "pool_submits": len(submits), "pool_responses": len(response_ids),
            "pool_unobserved_ids": sorted(unobserved_ids),
            "pool_pending_ids": sorted(set(submits) - response_ids - unobserved_ids),
            "pool_accepted": sum(bool(e["pool_accepted"]) for e in by("pool_response")),
            "accepted_difficulty": str(accepted_weight),
            "credited_window_difficulty": str(credited),
            "accepted_difficulty_per_hour": str(per_hour),
            "run_start_ns": start_ns, "work_window_end_ns": window_end_ns,
            "closeout_ns": closeout_ns,
            "quarantine_reasons": dict(Counter(e["reason"] for e in quarantine_events)),
            "same_work_second_proofs": same_work_second_proofs,
            "restrobe_excluded": False,
            "proofs": outcomes}


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: audit_continue.py RECEIPTS_DIR EVENTS.jsonl")
    print(json.dumps(audit(Path(sys.argv[1]), Path(sys.argv[2])), indent=2))
