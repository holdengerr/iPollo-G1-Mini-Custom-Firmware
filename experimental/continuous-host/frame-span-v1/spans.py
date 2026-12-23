"""Join only after successful direct-trial and launch-age reconciliation."""
from hashlib import sha256
import re


def reconcile(data, session, report, verified_age):
    def require(ok):
        if not ok:
            raise ValueError("inconsistent launch frame spans")

    jobs = report["by_generation"]
    stamps = report["launch_status"]["status_ms"]
    ages = verified_age["rows"]
    require(1 <= len(jobs) == len(stamps) == len(ages) <= 20)
    require(0 < session <= 0xffffffff and len(data) <= 4096 and data.endswith(b"\n"))
    header, *lines = data[:-1].split(b"\n")
    require(header == f"G1FS1 {session} {2*len(jobs)}".encode() and len(lines) == 2*len(jobs))
    rows = []
    previous = 0
    for i, age in enumerate(ages):
        job = i+1
        require(job == age["job"])
        status = stamps[i]
        start = status + age["status_to_start_ms"]
        ticks = []
        for phase, end in enumerate((status, start)):
            fields = lines[2*i+phase].split(b" ")
            require(len(fields) == 4 and all(re.fullmatch(rb"0|[1-9][0-9]{0,19}", x) for x in fields))
            j, k, first, last = map(int, fields)
            require((j,k,last) == (job,phase,end))
            require(max(previous,jobs[job]["issue_ms"]) <= first <= last < 2**64)
            previous = last
            ticks.append(first)
        rows.append(dict(job=job, status_first_ms=ticks[0], status_last_ms=status,
                         started_first_ms=ticks[1], started_last_ms=start,
                         between_frames_ms=ticks[1]-status))
    return dict(sha256=sha256(data).hexdigest(), rows=rows)
