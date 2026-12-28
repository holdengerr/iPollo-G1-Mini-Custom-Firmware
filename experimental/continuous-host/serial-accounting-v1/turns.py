"""Direct lifecycle summary only. The caller verifies the trial and known jobs."""

from collections import defaultdict
from statistics import median


def timing(rows):
    def need(ok):
        if not ok:
            raise ValueError("inconsistent direct proof event order")

    def stats(values):
        if not values:
            return {"observed": 0}
        return dict(
            observed=len(values),
            minimum=min(values),
            median=median(values),
            maximum=max(values),
        )

    by = defaultdict(
        lambda: dict(
            extract_to_first=[],
            first_to_retire=[],
            extract_to_unsent_clear=[],
            first_to_sent_clear=[],
            no_extraction_event=0,
            open_before_first=0,
            open_after_first=0,
            clear_without_observed_launch=0,
            retired_after_retry=0,
        )
    )
    seen = set()
    for row in rows:
        need(
            len(row) == 14 and all(type(v) is int and 0 <= v <= 0xFFFFFFFF for v in row)
        )
        (
            rid,
            job,
            extract,
            x,
            q,
            first,
            n,
            frames,
            writes,
            ack,
            end,
            terminal,
            verdict,
            new,
        ) = row
        need(0 < rid <= 1024 and rid not in seen and job > 0)
        seen.add(rid)
        need(q <= x <= 1 and n <= 3 and terminal in (0, 8, 9, 10))
        need((x or not extract) and (not n or q) and (n or not first))
        need((terminal or not end) and (not terminal or q))
        need(
            (not new or (terminal in (8, 9) and new > job))
            and ((1 <= verdict <= 4) if terminal == 10 else verdict == 0)
        )
        g = by[job]
        if not x:
            # A wire frame may precede the journal event or fall beyond coverage.
            g["no_extraction_event"] += 1
            continue
        if n:
            need(first >= extract)
            g["extract_to_first"].append(first - extract)
        if not terminal:
            g["open_after_first" if n else "open_before_first"] += 1
            continue
        need((terminal == 8) == (n == 0))
        if terminal in (8, 9) and not new:
            g["clear_without_observed_launch"] += 1
        if terminal == 8:
            need(end >= extract)
            g["extract_to_unsent_clear"].append(end - extract)
        else:
            need(end >= first)
            g["first_to_retire" if terminal == 10 else "first_to_sent_clear"].append(
                end - first
            )
            if terminal == 10 and n > 1:
                g["retired_after_retry"] += 1
    return {
        job: {k: stats(v) if isinstance(v, list) else v for k, v in g.items()}
        for job, g in by.items()
    }
