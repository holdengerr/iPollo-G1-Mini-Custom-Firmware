"""Offline lifecycle totals from two complete, frozen direct-engine snapshots.

Only consume snapshots accepted by the matching version of obs_read. The
caller must establish continuous identity and retain independent gap reports.
"""
from dataclasses import dataclass

FIELDS = (
    "launch ready blocked extracted enqueued first retry expired cleared_unsent "
    "cleared_sent retired ignored polls full_copy depth peak admitted stale "
    "invalid duplicate lost_events lost_snapshots defers job"
).split()
GAUGES = {"peak", "depth"}
EVENTS = FIELDS[:12]
MAX = (1 << 32) - 1
LIMIT = 1 << 30


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


@dataclass(frozen=True)
class Snapshot:
    session: int
    turn: int
    through: int
    words: tuple

    def check(self):
        require(len(self.words) == len(FIELDS), "layout")
        require(all(type(x) is int and 0 <= x < MAX
                    for x in (self.turn, self.through, *self.words)), "saturation or range")
        require(type(self.session) is int and 0 < self.session <= MAX, "session")
        require(0 < self.turn < LIMIT and self.turn % 16384 == 0, "turn")
        c = dict(zip(FIELDS, self.words))
        require(0 < c["launch"] <= c["job"], "generation")
        require(c["depth"] <= c["peak"] <= min(4, c["enqueued"]), "occupancy")
        require(not c["blocked"] or c["peak"] == 4, "blocked below capacity")
        check_flow(c)
        require(c["enqueued"] == c["retired"] + c["cleared_sent"] +
                c["cleared_unsent"] + c["depth"], "queue balance")
        c["unsent"] = c["enqueued"] - c["first"] - c["cleared_unsent"]
        require(0 <= c["unsent"] <= c["depth"], "unsent balance")
        require(c["retry"] <= 2 * c["first"], "attempts")
        c["rescues"] = self.through - sum(c[k] for k in EVENTS) - c["full_copy"]
        require(0 <= c["rescues"] <= 3 * c["launch"], "extra events")
        require(c["lost_events"] <= self.through, "lost events")
        return c


def check_flow(c):
    require(c["expired"] == 0, "terminal stop cannot publish")
    require(c["polls"] >= c["ready"] == c["extracted"] + c["blocked"], "READY")
    require(c["extracted"] == c["enqueued"], "extraction")
    require(c["full_copy"] <= c["blocked"], "cancelled full")
    require(c["retired"] == sum(c[k] for k in ("admitted", "stale", "invalid", "duplicate")),
            "retirements")
    require(c["cleared_sent"] + c["cleared_unsent"] <= 4 * c["launch"], "clears")


def compare(start, end):
    """Compute aggregate changes. Never infer unique or pool-eligible proofs."""
    a, b = start.check(), end.check()
    require(start.session == end.session and end.turn > start.turn, "identity or order")
    d = {k: b[k] - a[k] for k in a if k not in GAUGES | {"unsent"}}
    turns = end.turn - start.turn
    require(turns <= d["polls"] <= 2 * turns, "capture cadence")
    require(min(d.values()) >= 0, "counter regression")
    require(a["peak"] <= b["peak"] and
            (b["peak"] == a["peak"] or b["peak"] <= a["depth"] + d["enqueued"]), "peak")
    require((d["job"] == 0) == (d["launch"] == 0) and d["launch"] <= d["job"], "job")
    require(d["rescues"] <= 3 * (d["launch"] + 1), "rescues")
    require(not d["blocked"] or a["depth"] + d["enqueued"] >= 4, "cannot fill queue")
    check_flow(d)
    old_unsent = a["unsent"]
    old_sent = a["depth"] - old_unsent
    require(d["retry"] <= 2 * (old_sent + d["first"]), "retry source")
    # gl_due chooses the oldest eligible ID. Unsent slots are always due.
    # A clean cutoff removes a generation prefix, and an ACK needs a prior
    # complete handoff. Thus remaining unsent slots are an enqueue suffix.
    new_unsent = min(b["unsent"], d["enqueued"])
    left_unsent = d["enqueued"] - new_unsent
    old_left = old_unsent - (b["unsent"] - new_unsent)
    require(0 <= old_left <= old_unsent, "old cohort")
    # Old queued results can receive their first grant or retire after another
    # job starts. A READY observation alone carries no result identity.
    def new_range(count, old, capacity):
        lo = max(0, count - old)
        hi = min(count, capacity)
        require(lo <= hi, "cohort balance")
        return [lo, hi]

    first = new_range(d["first"], old_left, left_unsent)
    live = new_range(b["depth"] - b["unsent"], old_sent + old_left, first[1])
    return {
        "turns": turns, "events": end.through - start.through,
        "counts": {k: v for k, v in d.items() if k != "job"},
        "depth": [a["depth"], b["depth"]], "unsent": [old_unsent, b["unsent"]],
        "jobs": [a["job"], b["job"]],
        "capture_job": b["job"] if not d["launch"] else None,
        "new_first": first,
        "new_cleared_unsent": new_range(d["cleared_unsent"], old_left, left_unsent),
        "new_retired": new_range(d["retired"], old_sent + old_left, first[1]),
        "new_outstanding": [x + new_unsent for x in live],
        "new_unsent": new_unsent,
    }
