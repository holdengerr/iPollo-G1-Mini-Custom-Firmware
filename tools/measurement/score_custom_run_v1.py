#!/usr/bin/env python3
"""Score saved custom-host JSONL/host-events; optional same-boot run metadata.

Usage: python score_custom_run_v1.py EVENTS [META.json]
Only actual pool_response events count as accepted work. Power is never guessed.
"""
from __future__ import annotations

from decimal import Decimal, InvalidOperation
from pathlib import Path
from statistics import median
import json
import sys

NSEC = Decimal(1_000_000_000)


def dec(value, name):
    try:
        x = Decimal(str(value))
    except (InvalidOperation, ValueError, TypeError) as exc:
        raise ValueError(f"invalid {name}") from exc
    if not x.is_finite() or x <= 0:
        raise ValueError(f"invalid {name}")
    return x


def read_events(path):
    rows = []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line.startswith("{"):
            rows.append(json.loads(line))
    return rows


def one(rows, kind):
    found = [r for r in rows if r.get("event") == kind]
    if len(found) != 1:
        raise ValueError(f"expected exactly one {kind}, got {len(found)}")
    return found[0]


def score(rows, meta=None):
    meta = meta or {}
    start = int(meta.get("start_monotonic_ns", one(rows, "run_start")["monotonic_ns"]))
    end = int(meta.get("end_monotonic_ns", one(rows, "run_end")["monotonic_ns"]))
    if end <= start:
        raise ValueError("invalid run bounds")
    duration = Decimal(end - start) / NSEC
    submits = {}
    for row in rows:
        if row.get("event") != "pool_submit":
            continue
        sid = str(row["submit_id"])
        if sid in submits:
            raise ValueError(f"duplicate submit ID {sid}")
        ts = int(row["submit_monotonic_ns"])
        if not start <= ts <= end:
            raise ValueError(f"submit outside run {sid}")
        submits[sid] = row
    accepted = rejected = stale = duplicate = 0
    accepted_weight = Decimal(0)
    latencies = []
    responses = set()
    late_responses = set()
    for row in rows:
        if row.get("event") != "pool_response":
            continue
        sid = str(row["submit_id"])
        if sid not in submits or sid in responses:
            raise ValueError(f"unmatched or repeated response {sid}")
        responses.add(sid)
        prior = submits[sid]
        for key in ("generation_id", "pool_generation", "pool_job_id", "height",
                    "difficulty", "cmd00_sha256", "cmd04_sha256", "proof_signature"):
            if str(row.get(key)) != str(prior.get(key)):
                raise ValueError(f"response {sid} mismatches submit {key}")
        ts = int(row["response_monotonic_ns"])
        submit_ns = int(prior["submit_monotonic_ns"])
        if ts < submit_ns:
            raise ValueError(f"response precedes submit {sid}")
        if ts > end:
            late_responses.add(sid)
            continue  # visible, but not credited inside this run
        if type(row.get("pool_accepted")) is not bool:
            raise ValueError(f"missing Boolean pool decision {sid}")
        latencies.append(Decimal(ts - submit_ns) / Decimal(1_000_000))
        if row["pool_accepted"]:
            accepted += 1
            accepted_weight += dec(row["difficulty"], "accepted difficulty")
        else:
            rejected += 1
            reason = str(row.get("rejection_text") or row.get("pool_error") or "").lower()
            stale += any(x in reason for x in ("stale", "too late", "not found"))
            duplicate += "duplicate" in reason
    recovery_s = operational_s = operational_weight_per_s = None
    if "recovery_start_monotonic_ns" in meta or "recovery_end_monotonic_ns" in meta:
        a = int(meta["recovery_start_monotonic_ns"])
        b = int(meta["recovery_end_monotonic_ns"])
        if not end <= a <= b:
            raise ValueError("recovery bounds must follow run on the same boot")
        recovery_s = Decimal(b-a)/NSEC
        operational_s = Decimal(b-start)/NSEC
        operational_weight_per_s = accepted_weight/operational_s
    watts = meta.get("measured_mean_wall_watts")
    energy_kwh = None if watts is None else dec(watts, "measured wall watts")*duration/Decimal(3_600_000)
    quarantine = [r for r in rows if r.get("event") == "result_quarantined"]
    return {
        "run_seconds": str(duration), "accepted": accepted, "rejected": rejected,
        "stale_rejections": stale, "duplicate_rejections": duplicate,
        "unresolved_submit_ids": sorted(set(submits)-responses),
        "late_response_ids": sorted(late_responses),
        "accepted_difficulty": str(accepted_weight),
        "accepted_difficulty_per_second": str(accepted_weight/duration),
        "accepted_difficulty_per_hour": str(accepted_weight*3600/duration),
        "response_latency_ms_median": str(median(latencies)) if latencies else None,
        "response_latency_ms_max": str(max(latencies)) if latencies else None,
        "quarantined_result_count": len(quarantine),
        "quarantine_reasons": {k:sum(r.get("reason")==k for r in quarantine)
                               for k in sorted({r.get("reason") for r in quarantine})},
        "recovery_seconds": None if recovery_s is None else str(recovery_s),
        "operational_window_seconds": None if operational_s is None else str(operational_s),
        "operational_accepted_difficulty_per_second": None if operational_weight_per_s is None
                                                      else str(operational_weight_per_s),
        "measured_wall_energy_kwh": None if energy_kwh is None else str(energy_kwh),
        "accepted_difficulty_per_kwh": None if energy_kwh is None else str(accepted_weight/energy_kwh),
    }


if __name__ == "__main__":
    if len(sys.argv) not in (2,3):
        raise SystemExit(__doc__)
    metadata = json.loads(Path(sys.argv[2]).read_text()) if len(sys.argv)==3 else {}
    print(json.dumps(score(read_events(sys.argv[1]), metadata), indent=2, sort_keys=True))
