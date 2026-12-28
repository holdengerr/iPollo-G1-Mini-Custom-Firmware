"""Decompose saved host windows without assuming ASIC clock or proof rate units.

Input: original JSON-lines host.stdout. Output: one JSON object to stdout.
Only same-run monotonic timestamps are used. Proof counts are host-visible frames,
not estimates of latent ASIC output or pool-credited difficulty.
"""

import argparse
import json
from collections import Counter
from pathlib import Path
from statistics import median


def events(path: Path):
    result = []
    for line_number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        if not line.startswith("{"):
            continue
        obj = json.loads(line)
        assert isinstance(obj.get("event"), str), (line_number, "missing event")
        if "monotonic_ns" not in obj and obj["event"] == "pool_response":
            obj["monotonic_ns"] = obj.get("response_monotonic_ns")
        assert isinstance(obj.get("monotonic_ns"), int), (line_number, "missing monotonic time")
        result.append(obj)
    assert result and result[0]["event"] == "run_start"
    # V9 emits a result_acked receipt after synchronous verification; its
    # timestamp refers to the earlier ACK, so line order is not timestamp order.
    return result


def analyze(items):
    start = items[0]["monotonic_ns"]
    ends = [e["monotonic_ns"] for e in items if e["event"] == "run_end"]
    assert len(ends) == 1, "one terminal run_end required"
    end = ends[0]
    dispatch = [e for e in items if e["event"] in {"work_dispatch", "work_attempt"}]
    accepted = [e for e in items if e["event"] == "work_accepted"]
    proofs = [e for e in items if e["event"] == "cmd05_enqueued"]
    assert len(dispatch) == len(accepted), "incomplete work acceptance; exclude from comparison"
    assert all(int(a.get("generation_id", a.get("candidate_generation"))) == int(b["generation_id"])
               for a, b in zip(dispatch, accepted))
    assert all(start <= e["monotonic_ns"] <= end for e in items)
    by_gen = {int(e["generation_id"]): e for e in accepted}
    proof_latency = []
    for e in proofs:
        gen = e.get("current_generation")
        if gen is not None and int(gen) in by_gen:
            delta = (e["monotonic_ns"] - by_gen[int(gen)]["monotonic_ns"]) / 1e9
            assert delta >= 0
            proof_latency.append(delta)
    # Only direct ACK->next dispatch gaps are observable. A proof may belong to
    # earlier work, so this is host scheduling time, not per-work ASIC latency.
    post_ack_gaps = []
    for proof in proofs:
        nxt = next((d for d in dispatch if d["monotonic_ns"] > proof["monotonic_ns"]), None)
        if nxt:
            post_ack_gaps.append((nxt["monotonic_ns"] - proof["monotonic_ns"]) / 1e9)
    no_proof_dispatch = Counter(e.get("reason", "") for e in dispatch)
    quarantine = Counter(e.get("reason", "") for e in items if e["event"] == "result_quarantined")
    accepted_pool = [e for e in items if e["event"] == "pool_response" and e.get("pool_accepted")]
    duration = (end - start) / 1e9
    return {
        "duration_seconds": duration,
        "work_dispatch": len(dispatch),
        "work_accepted": len(accepted),
        "cmd04_ack": len(proofs),
        "pool_accepted_count": len(accepted_pool),
        "dispatch_per_minute": len(dispatch) * 60 / duration,
        "cmd04_ack_per_minute": len(proofs) * 60 / duration,
        "pool_accept_count_per_minute": len(accepted_pool) * 60 / duration,
        "proof_per_dispatch": len(proofs) / len(dispatch) if dispatch else None,
        "dispatch_reasons": dict(no_proof_dispatch),
        "quarantine_reasons": dict(quarantine),
        "accepted_to_current_ack_seconds": {
            "count": len(proof_latency), "median": median(proof_latency) if proof_latency else None,
            "max": max(proof_latency) if proof_latency else None,
        },
        "ack_to_next_dispatch_seconds": {
            "count": len(post_ack_gaps), "sum": sum(post_ack_gaps),
            "median": median(post_ack_gaps) if post_ack_gaps else None,
            "max": max(post_ack_gaps) if post_ack_gaps else None,
        },
        "limits": [
            "Pool-accept count is not difficulty-weighted unless all difficulty values are checked separately.",
            "Ack-to-dispatch gaps may overlap other host activity and are not ASIC idle time.",
            "No physical clock, power, or latent ASIC proof rate is measured.",
        ],
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("host_stdout", type=Path)
    args = parser.parse_args()
    print(json.dumps(analyze(events(args.host_stdout)), indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
