"""Supplemental evidence after successful direct-worker trial verification."""
import re
from hashlib import sha256


def require(ok):
    if not ok:
        raise ValueError("inconsistent launch-age receipt")


def reconcile(data, session, frames, report):
    jobs = report['by_generation']
    turns = report['replacement_turns']['launch_turns']
    stamps = report['launch_status']['status_ms']
    require(1 <= len(jobs) == len(stamps) <= 20 and set(turns) == set(jobs))
    require(data.endswith(b'\n') and len(data) <= 32768)
    header, *lines = data[:-1].split(b'\n')
    require(header == f'G1LA1 {session} {len(jobs)} 0'.encode() and len(lines) == len(jobs))
    rows = []
    last = 0
    for index, line in enumerate(lines, 1):
        fields = line.split(b' ')
        require(len(fields) == 5 and all(re.fullmatch(rb'0|[1-9][0-9]{0,19}', x) for x in fields))
        job, seq, floor, status, start = map(int, fields)
        require(job == index and 0 < seq <= len(frames) and seq >= last and floor > 0)
        last = seq
        n, _, sent, pre, checked = frames[seq-1]
        require(n == seq and floor+20 == pre <= checked <= status)
        j = jobs[job]
        require(j['issue_ms'] <= status == stamps[index-1] <= start <= j['first_started_observation_ms'])
        require(start-floor < 1000)
        following = frames[seq] if seq < len(frames) else None
        if following:
            require(j['first_started_observation_ms'] <= following[3])
        turn = turns[job]
        if turn is not None:
            require(sent < turn)
            if following:
                require(turn < following[2])
        rows.append(dict(job=job, selected=seq, status_to_start_ms=start-status,
                         floor_age_at_status_ms=status-floor, floor_age_at_start_ms=start-floor,
                         remaining_to_limit_ms=1000-(start-floor),
                         next_input_tied=bool(following and start == following[3]),
                         launch_turn_observed=turn is not None))
    return dict(sha256=sha256(data).hexdigest(), rows=rows,
                minimum_remaining_ms=min(r['remaining_to_limit_ms'] for r in rows))
