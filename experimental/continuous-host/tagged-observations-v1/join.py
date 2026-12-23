"""Bound temperature age at a post-parse check on one monotonic timebase.

Assumes one uninterrupted firmware instance, exclusive command ownership,
ordered complete UART observations and coherent stable RAM reads. All input
times come from the same host boot. This is an offline diagnostic only.
"""

from bisect import bisect_left, bisect_right


MS = 1_000_000
LAST_EVEN = (1 << 32) - 2


def _require(ok, message):
    if not ok:
        raise ValueError(message)


def _rows(data, size):
    for row in data:
        _require(isinstance(row, (tuple, list)) and len(row) == size and
                 all(type(v) is int and 0 <= v < 2**64 for v in row),
                 "invalid observation")
        yield row


def join(frames, queries, reads, issue_ns):
    """Return conditional bounds. Contradictory evidence raises ValueError.

    frames:  [seq, sample_turn, send_turn, preparse_ms, checked_ms]
    queries: [tag, seq, sample_turn, request_ms, preparse_ms, checked_ms]
    reads:   [begin_ns, end_ns, ram_seq, phase], stable pairs only
    issue_ns precedes the third rail command, which releases active sampling.

    Millisecond stamps are floored. A wide upper bound alone is inconclusive.
    Only a lower bound over 20 ms demonstrates a late software validation.
    No physical aperture, FIFO arrival time or future latency is inferred.
    """
    _require(type(issue_ns) is int and 0 < issue_ns < 2**64, "invalid issue")
    frames = list(_rows(frames, 5))
    _require(0 < len(frames) < 2**30, "missing or excessive frame count")
    ends = []
    last_send = -1
    previous_check = 0
    for i, (seq, sample, sent, pre, checked) in enumerate(frames, 1):
        _require(seq == i and (i != 1 or sample == 0) and
                 last_send < sample <= sent < 2**30 and sent - sample < 1024 and
                 sent % 64 == 1 and previous_check <= pre <= checked and pre > 0,
                 "discontinuous frame")
        ends.append((checked + 1) * MS)
        last_send, previous_check = sent, checked

    tags = {}
    last_seq = last_check = 0
    for i, (tag, seq, turn, request, pre, checked) in enumerate(_rows(queries, 6), 1):
        _require(tag == i and last_seq < seq <= len(frames) and seq > 1 and
                 frames[seq-1][1] == turn and frames[seq-1][3] == pre and
                 frames[seq-1][4] <= checked and last_check <= request <= pre and
                 (request + 1) * MS > issue_ns, "inconsistent query")
        tags[seq] = (tag, request * MS)
        last_seq, last_check = seq, checked

    # A query precedes its own conversion and every subsequent conversion.
    # A post-parse timestamp for frame i need not precede conversion i+1.
    starts = []
    lower = issue_ns
    for seq in range(1, len(frames) + 1):
        if seq in tags:
            lower = max(lower, tags[seq][1])
        starts.append(lower)

    # At least one pre-arm and one first-rail conversion precede active
    # service. Each commits +2 in RAM without producing a UART sequence.
    # During active service RAM(n) = offset + 2*n, including tagged frames.
    lo, hi = 4, LAST_EVEN - 2 * len(frames)
    previous_end = previous_ram = previous_phase = 0
    generations, observed, finished = [], [], []
    for begin, end, ram, phase in _rows(reads, 4):
        _require(previous_end <= begin <= end and begin > 0 and
                 previous_phase <= phase <= 3 and phase >= 1 and
                 ram % 2 == 0 and previous_ram + 2*(phase-previous_phase) <= ram <= LAST_EVEN,
                 "invalid stable generation")
        # Every checked frame definitely preceding this read is committed.
        completed = bisect_right(ends, begin)
        if phase < 3:
            _require(not completed, "startup phase after active frame")
            lo = max(lo, ram + 2*(2-phase))
        else:
            hi = min(hi, ram - 2*max(1, completed))
            # A read definitely before conversion n must have a strictly
            # smaller generation. Gaps leave a range of possible offsets.
            # A shared clock tick alone does not order two observations.
            j = bisect_right(starts, end)
            if j < len(starts):
                lo = max(lo, ram - 2*j)
        generations.append(ram)
        observed.append(begin)
        finished.append(end)
        previous_end, previous_ram, previous_phase = end, ram, phase
    _require(lo <= hi, "no consistent active sequence offset")

    rows = []
    for seq, (lower, until) in enumerate(zip(starts, ends), 1):
        # Only a strictly earlier generation proves the current conversion
        # followed the observation. A duplicate can tighten the NEXT bound.
        j = bisect_left(generations, lo + 2*seq)
        if j:
            lower = max(lower, observed[j-1])
        _require(lower < until, "empty observation interval")
        age = until - lower
        # A stable read at or past even the largest candidate generation
        # completes after conversion n. Validation follows the final byte's
        # preparse stamp. This lower bound excludes post-parse scheduling.
        k = bisect_left(generations, hi + 2*seq)
        minimum = 0
        if k < len(finished):
            _require(finished[k] >= lower, "publication before conversion")
            minimum = max(0, frames[seq-1][3]*MS - finished[k])
        _require(minimum < age, "inconsistent latency bounds")
        rows.append(dict(seq=seq, tag=tags[seq][0] if seq in tags else 0,
                         lower_ns=lower, checked_before_ns=until,
                         age_lower_ns=minimum, age_upper_ns=age,
                         within_20ms=age <= 20*MS, over_20ms=minimum > 20*MS))
    covered = sum(row["within_20ms"] for row in rows)
    late = sum(row["over_20ms"] for row in rows)
    return dict(offset_min=lo, offset_max=hi, offset_exact=lo == hi,
                frames=len(rows), tagged=len(tags), untagged=len(rows)-len(tags),
                within_20ms=covered, over_20ms=late, inconclusive=len(rows)-covered-late,
                untagged_within_20ms=sum(row["within_20ms"] for row in rows
                                         if not row["tag"]), bounds=rows)
