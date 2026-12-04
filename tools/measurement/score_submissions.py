#!/usr/bin/env python3
"""Score a bounded mining run from independently recorded pool responses.

Usage: score_submissions.py RUN.json EVENTS.jsonl
RUN.json has start_monotonic_ns and end_monotonic_ns, and optionally
mean_wall_watts and electricity_usd_per_kwh. No estimate is substituted for
missing power or difficulty data.
"""

import json
import sys
from decimal import Decimal, InvalidOperation
from pathlib import Path


def load_json(path):
    return json.loads(Path(path).read_text(encoding="utf-8"))


def positive_decimal(value, label):
    try:
        number = Decimal(str(value))
    except (InvalidOperation, ValueError) as exc:
        raise ValueError(f"invalid {label}: {value!r}") from exc
    if not number.is_finite() or number <= 0:
        raise ValueError(f"invalid {label}: {value!r}")
    return number


def score(meta, events):
    events = list(events)
    start = int(meta["start_monotonic_ns"])
    end = int(meta["end_monotonic_ns"])
    if end <= start:
        raise ValueError("run window must have positive duration")
    seconds = Decimal(end - start) / Decimal(1_000_000_000)
    # A submit can be pending when the declared score window closes, even if
    # its response is captured later. Keep that boundary visible without
    # moving the score denominator or crediting the late response to the run.
    submits_in_window = {}
    for event in events:
        if event.get("event") != "pool_submit":
            continue
        submit_ns = int(event["submit_monotonic_ns"])
        if not start <= submit_ns <= end:
            continue
        submit_id = str(event["submit_id"])
        if not submit_id or submit_id in submits_in_window:
            raise ValueError(f"missing/duplicate pool submit_id {submit_id!r}")
        submits_in_window[submit_id] = submit_ns
    seen = set()
    responded_by_end = set()
    late_responses = set()
    accepted = rejected = stale = duplicate = 0
    accepted_work = Decimal(0)
    missing_difficulty = 0
    latencies_ms = []
    generations = set()
    for event in events:
        if event.get("event") != "pool_response":
            continue
        decision = event.get("pool_accepted")
        if type(decision) is not bool:
            raise ValueError(f"pool_accepted must be a Boolean for submit_id {event.get('submit_id')!r}")
        response_ns = int(event["response_monotonic_ns"])
        submit_id = str(event["submit_id"])
        if response_ns > end and submit_id in submits_in_window:
            if submit_id in late_responses:
                raise ValueError(f"duplicate late pool response submit_id {submit_id}")
            late_responses.add(submit_id)
        if not start <= response_ns <= end:
            continue
        if submit_id in seen:
            raise ValueError(f"duplicate pool response submit_id {submit_id}")
        seen.add(submit_id)
        if submit_id in submits_in_window:
            responded_by_end.add(submit_id)
        generations.add(str(event.get("generation_id", "unknown")))
        if decision:
            accepted += 1
            if event.get("difficulty") is None:
                missing_difficulty += 1
            else:
                accepted_work += positive_decimal(event["difficulty"], "difficulty")
        else:
            rejected += 1
            reason = str(event.get("rejection_text", "")).lower()
            if "stale" in reason or "too late" in reason or "not found" in reason:
                stale += 1
            if "duplicate" in reason:
                duplicate += 1
        if event.get("submit_monotonic_ns") is not None:
            latency = (response_ns - int(event["submit_monotonic_ns"])) / 1_000_000
            if latency < 0:
                raise ValueError(f"negative response latency for {submit_id}")
            latencies_ms.append(latency)
    if responded_by_end & late_responses:
        raise ValueError("pool submission has responses both inside and after the score window")
    pending_at_end = set(submits_in_window) - responded_by_end
    result = {
        "duration_seconds": float(seconds),
        "distinct_generations_with_pool_responses": len(generations),
        "accepted": accepted,
        "rejected": rejected,
        "stale_rejections": stale,
        "duplicate_rejections": duplicate,
        "submit_events_in_window": len(submits_in_window),
        "pending_submissions_at_end": len(pending_at_end),
        "late_responses_for_window_submissions": len(late_responses),
        "unresolved_submissions_in_capture": len(pending_at_end - late_responses),
        "accepted_difficulty_sum": None if missing_difficulty else str(accepted_work),
        "difficulty_missing_accepted": missing_difficulty,
        "accepted_work_per_second": None if missing_difficulty else float(accepted_work / seconds),
        "accepted_per_hour": float(Decimal(accepted) / seconds * 3600),
        "response_latency_ms_median": None,
        "wall_energy_kwh": None,
        "accepted_work_per_kwh": None,
        "electricity_cost_usd": None,
    }
    if latencies_ms:
        sorted_latency = sorted(latencies_ms)
        middle = len(sorted_latency) // 2
        result["response_latency_ms_median"] = (sorted_latency[middle] if len(sorted_latency) % 2
                                                 else (sorted_latency[middle - 1] + sorted_latency[middle]) / 2)
    if meta.get("mean_wall_watts") is not None:
        watts = positive_decimal(meta["mean_wall_watts"], "mean_wall_watts")
        energy = watts * seconds / Decimal(3_600_000)
        result["wall_energy_kwh"] = float(energy)
        if not missing_difficulty:
            result["accepted_work_per_kwh"] = float(accepted_work / energy)
        if meta.get("electricity_usd_per_kwh") is not None:
            rate = positive_decimal(meta["electricity_usd_per_kwh"], "electricity_usd_per_kwh")
            result["electricity_cost_usd"] = float(rate * energy)
    return result


def main():
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    meta = load_json(sys.argv[1])
    with Path(sys.argv[2]).open(encoding="utf-8") as source:
        events = [json.loads(line) for line in source if line.strip()]
    print(json.dumps(score(meta, events), indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
