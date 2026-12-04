#!/usr/bin/env python3
"""Describe audited custom-mining yield, with count-only uncertainty.

Usage: python score_archives.py AUDIT_OR_METRICS.json [...]
Supports frozen hour HOUR_AUDIT.json and 10-minute SUSTAINED_METRICS.json.
The Poisson interval is descriptive under an independent stationary count
model; it is not a causal treatment interval or a model for mixed difficulty.
"""
from __future__ import annotations

import json
import math
import sys
import csv
from decimal import Decimal
from pathlib import Path


def poisson_cdf(k: int, mean: float) -> float:
    if mean == 0:
        return 1.0
    term = math.exp(-mean)
    total = term
    for i in range(1, k + 1):
        term *= mean / i
        total += term
    return total


def inverse_cdf(k: int, target: float) -> float:
    low, high = 0.0, max(1.0, float(k + 1))
    while poisson_cdf(k, high) > target:
        high *= 2
    for _ in range(80):
        mid = (low + high) / 2
        if poisson_cdf(k, mid) > target:
            low = mid
        else:
            high = mid
    return (low + high) / 2


def poisson_count_interval(count: int) -> tuple[float, float]:
    if count < 0:
        raise ValueError("negative accepted count")
    lower = 0.0 if count == 0 else inverse_cdf(count - 1, 0.975)
    upper = inverse_cdf(count, 0.025)
    return lower, upper


def positive(value: object, name: str) -> Decimal:
    result = Decimal(str(value))
    if not result.is_finite() or result <= 0:
        raise ValueError(f"invalid {name}")
    return result


def extract(path: Path) -> dict:
    if path.suffix.lower() == ".csv":
        return extract_stock_counter(path)
    data = json.loads(path.read_text(encoding="utf-8"))
    if "host_window" in data and "responses" in data:
        seconds = positive(data["host_window"]["duration_seconds"], "duration")
        accepted = [r for r in data["responses"] if r["accepted"] is True]
        if len(accepted) != data["pool_accepted"]:
            raise ValueError("hour accepted count differs from response ledger")
        difficulties = [positive(r["difficulty"], "difficulty") for r in accepted]
        difficulty = sum(difficulties, Decimal(0))
        if difficulty != Decimal(data["accepted_difficulty_sum"]):
            raise ValueError("hour accepted difficulty differs from response ledger")
        proofs = int(data["proof_count"])
        quarantines = sum(data["quarantine_counts"].values())
        pending = len(data["pending_submit_ids"])
        rejects = int(data["pool_rejected"])
        audit = "independent_hour"
    elif "measured_host_window_seconds" in data and "accepted_share_receipts" in data:
        seconds = positive(data["measured_host_window_seconds"], "duration")
        accepted = data["accepted_share_receipts"]
        if len(accepted) != data["pool_accepted_shares"]:
            raise ValueError("ten-minute accepted count differs from receipt ledger")
        difficulties = [positive(r["difficulty"], "difficulty") for r in accepted]
        difficulty = sum(difficulties, Decimal(0))
        if difficulty != Decimal(data["accepted_difficulty_total"]):
            raise ValueError("ten-minute accepted difficulty differs from receipt ledger")
        proofs = int(data["captured_result_frames"])
        quarantines = sum(data["proof_quarantines"].values())
        pending = int(data["pending_submissions_at_end"])
        rejects = sum(data["pool_rejections"].values())
        audit = "archived_ten_minute"
    else:
        raise ValueError(f"unsupported audited archive: {path}")
    count = len(accepted)
    rate = difficulty * Decimal(3600) / seconds
    unit_difficulty = all(d == 1 for d in difficulties)
    limits = poisson_count_interval(count) if unit_difficulty else None
    return {
        "archive": str(path), "audit_type": audit,
        "host_window_seconds": str(seconds), "accepted_count": count,
        "accepted_difficulty": str(difficulty),
        "difficulty_per_host_hour": str(rate),
        "count_poisson_95_per_hour": ([round(x * 3600 / float(seconds), 3) for x in limits]
                                      if limits else None),
        "count_interval_assumptions": ("stationary independent difficulty-1 count; descriptive only"
                                        if limits else "not applicable to mixed difficulty"),
        "exact_proofs": proofs, "quarantined_valid_proofs": quarantines,
        "captured_pool_rejects": rejects, "pending_submissions": pending,
        "measured_wall_watts": None, "measured_wall_efficiency": None,
    }


def extract_stock_counter(path: Path) -> dict:
    """Describe the measurement phase of an archived stock counter CSV.

    Counter deltas establish accepted event counts, not share difficulties.
    """
    with path.open(newline="", encoding="utf-8-sig") as stream:
        rows = [row for row in csv.DictReader(stream) if row.get("phase") == "measure"]
    if len(rows) < 2:
        raise ValueError("stock CSV has fewer than two measurement rows")
    first, last = rows[0], rows[-1]
    epochs = [Decimal(row["epoch"]) for row in rows]
    if any(b <= a for a, b in zip(epochs, epochs[1:])):
        raise ValueError("stock measurement timestamps are not increasing")
    seconds = positive(epochs[-1] - epochs[0], "stock duration")
    counts = [Decimal(row["accepted"]) for row in rows]
    if any(c != c.to_integral_value() or c < 0 for c in counts):
        raise ValueError("stock accepted counter is invalid")
    if any(b < a for a, b in zip(counts, counts[1:])):
        raise ValueError("stock accepted counter decreased")
    count = int(counts[-1] - counts[0])
    clocks = {(row["primary"], row["secondary"]) for row in rows}
    limits = poisson_count_interval(count)
    return {
        "archive": str(path), "audit_type": "stock_counter_only",
        "host_window_seconds": str(seconds), "accepted_count": count,
        "accepted_difficulty": None, "difficulty_per_host_hour": None,
        "raw_accepted_per_minute": str(Decimal(count) * 60 / seconds),
        "count_poisson_95_per_hour": [round(x * 3600 / float(seconds), 3) for x in limits],
        "count_interval_assumptions": "stationary independent accepted-event count; descriptive only; difficulty unknown",
        "exact_proofs": None, "quarantined_valid_proofs": None,
        "captured_pool_rejects": None, "pending_submissions": None,
        "displayed_clock_pairs": sorted([list(pair) for pair in clocks]),
        "measurement_first_epoch": str(epochs[0]), "measurement_last_epoch": str(epochs[-1]),
        "measured_wall_watts": None, "measured_wall_efficiency": None,
    }


def main() -> None:
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    rows = [extract(Path(name)) for name in sys.argv[1:]]
    print(json.dumps({"schema": "g1mini-audited-yield-descriptive-v1",
                      "matched_experiment": False,
                      "causal_gain_estimate": None,
                      "runs": rows}, indent=2))


if __name__ == "__main__":
    main()
