"""Focused receipt parser checks; no miner or frozen archive access."""
from analyze import analyze


def event(name, t, **kw):
    return {"event": name, "monotonic_ns": t, **kw}


def test_hour_style():
    rows = [event("run_start", 0),
            event("work_dispatch", 1, generation_id=1, reason="initial_or_post_result"),
            event("work_accepted", 2, generation_id=1),
            event("cmd05_enqueued", 10, current_generation=1),
            event("work_dispatch", 13, generation_id=2, reason="changed_job"),
            event("work_accepted", 14, generation_id=2),
            event("pool_response", 15, pool_accepted=True),
            event("run_end", 20)]
    out = analyze(rows)
    assert out["work_dispatch"] == 2 and out["cmd04_ack"] == 1
    assert out["ack_to_next_dispatch_seconds"]["sum"] == 3e-9
    assert out["pool_accepted_count"] == 1


def test_v9_style():
    rows = [event("run_start", 0),
            event("work_attempt", 1, candidate_generation=1, reason="initial_or_post_result"),
            event("work_accepted", 2, generation_id=1),
            event("cmd05_enqueued", 10, current_generation=1),
            event("work_attempt", 13, candidate_generation=2, reason="changed_job"),
            event("work_accepted", 14, generation_id=2),
            event("run_end", 20)]
    assert analyze(rows)["work_dispatch"] == 2
    rows.pop(5)
    try:
        analyze(rows)
    except AssertionError as exc:
        assert "incomplete work acceptance" in str(exc)
    else:
        raise AssertionError("truncated run was accepted")


if __name__ == "__main__":
    test_hour_style()
    test_v9_style()
    print("PASS receipt decomposition controls")
