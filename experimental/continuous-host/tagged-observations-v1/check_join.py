"""Run with python3 -B check_join.py. Synthetic timing boundaries only."""
import json
from join import join, MS


def stable(ms, generation, phase=3):
    return [ms*MS, (ms+4)*MS, generation, phase]


def main():
    frames = [[1, 0, 1, 117, 119], [2, 16, 65, 513, 518], [3, 80, 129, 921, 923]]
    queries = [[1, 2, 16, 500, 513, 519]]
    startup = [stable(60, 2, 1), stable(70, 4, 2)]
    prior = stable(480, 10)
    exact = startup + [prior, stable(600, 12), stable(904, 12)]
    result = join(frames, queries, exact, 100*MS)
    assert result["offset_min"] == result["offset_max"] == 8
    assert result["within_20ms"] == 3 and result["untagged_within_20ms"] == 2
    assert [r["age_upper_ns"] for r in result["bounds"]] == [20*MS, 19*MS, 20*MS]
    assert json.loads(json.dumps(result)) == result
    # Only evidence of prior publication can prove a late validation.
    for pre, late in [(924, 0), (925, 1)]:
        delayed = frames[:2] + [[3, 80, 129, pre, pre+5]]
        rows = startup + [prior, stable(600, 12), stable(900, 14)]
        data = join(delayed, queries, rows, 100*MS)
        assert data["over_20ms"] == late and data["inconclusive"] == 1-late
        assert data["bounds"][2]["age_lower_ns"] == (pre-904)*MS

    # A missed generation widens the range. The last read could already
    # be frame 3, so its timestamp cannot renew the bound for frame 3.
    gap = join(frames, queries, startup + [stable(90, 8, 2), stable(904, 14)], 100*MS)
    assert (gap["offset_min"], gap["offset_max"]) == (8, 10)
    assert gap["bounds"][2]["lower_ns"] == 500*MS and gap["inconclusive"] == 1
    # A read crossing the request edge gives no strict before relation.
    for start in (496, 497):
        cross = join(frames, queries, [stable(start, 10), stable(600, 12)], 100*MS)
        assert (cross["offset_min"], cross["offset_max"]) == (4, 8)
    sparse = join(frames, [], [], 100*MS-1)
    assert sparse["inconclusive"] == 3 and sparse["bounds"][0]["age_upper_ns"] == 20*MS+1
    # A skipped startup phase still requires one unsequenced conversion.
    transition = join(frames, [], [stable(80, 6, 1), stable(139, 10)], 100*MS)
    assert transition["offset_exact"] and transition["offset_min"] == 8

    for f, q, reads in [
        (frames[1:], queries, exact), (frames, [[1, 2, 16, 500, 514, 519]], exact),
        (frames, queries, [prior, stable(600, 10)]), (frames, queries, [stable(600, 9)]),
        (frames, queries, [stable(130, 4, 2)]), (frames, queries, [stable(80, 8)]),
        (frames, queries, [prior, stable(600, 12, 2)]),
    ]:
        try:
            join(f, q, reads, 100*MS)
        except ValueError:
            continue
        raise AssertionError("contradictory evidence accepted")
    print("thermal sequence, ambiguity, rounding and rejection checks passed")


if __name__ == "__main__":
    main()
