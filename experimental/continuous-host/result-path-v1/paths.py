"""Optional diagnostic. Inputs must come from one verified direct v2 trial."""
from collections import Counter
from hashlib import sha256
import re


def reconcile(data, session, report, credit, ledger):
    def need(ok):
        if not ok:
            raise ValueError("inconsistent result path")

    rx = report["host_rx"]
    tx = rx["reactor_tx"]
    count = rx["result_frames"]
    need(0 < session < 2**32 and 1 <= count <= 480 and not tx["queued_at_close"])
    need(ledger[:8] == b"G1PL0002" and len(data) <= 40960 and data.endswith(b"\n"))
    header, *lines = data[:-1].split(b"\n")
    need(header == f"G1RP1 {session} {count}".encode() and len(lines) == count)
    meta = credit.splitlines()[0].split()
    need(len(meta) == 7 and meta[:2] == [b"G1C1",str(session).encode()] and report["session"] == session)
    start, stop = map(int, meta[2:4])
    matched = {}
    for line in credit.splitlines():
        f = line.split()
        if f[:1] != [b"L"]:
            continue
        index, origin, _, _, pid = map(int, f[1:6])
        base = 24+512*index
        row = ledger[base:base+512]
        need(index >= 0 and len(row) == 512 and pid not in matched)
        need(int.from_bytes(row[24:28],"big") == session and
             int.from_bytes(row[28:32],"big") == origin and
             int.from_bytes(row[52:56],"big") == pid and 1 <= origin <= row[507])
        matched[pid] = (row[507], origin)
    seen, pending, totals, events = {}, [], Counter(), []
    previous = start
    queued = set()
    for line in lines:
        fields = line.split(b" ")
        need(len(fields) == 6 and all(re.fullmatch(rb"0|[1-9][0-9]{0,19}", x) for x in fields))
        job,pid,path,depth,first,last = map(int,fields)
        need(job in report["by_generation"] and 0 < pid < 2**32 and path in (1,2,3))
        need(previous <= first <= last <= stop < 2**64 and first >= report["by_generation"][job]["issue_ms"])
        previous = last
        need(seen.setdefault(pid,job) == job)
        if pid in matched:
            need(matched[pid][0] == job)
        life = report["replacement_turns"]["results"].get(pid)
        if life is not None:
            need(life["capture_job"] == job)
        before = depth - (path == 1)
        need(1 <= depth <= 4 and 0 <= before <= len(pending))
        # Only FIFO removals can occur between successive result callbacks.
        pending = pending[len(pending)-before:]
        need((pid in pending) == (path == 2))
        if path == 1:
            queued.add(pid)
            pending.append(pid)
        elif path == 3:
            need(depth == 4)
        totals[path] += 1
        events.append(dict(observed=job, proof_id=pid, matched=matched.get(pid,(None,None))[1],
                           action=("queued","pending_copy","deferred")[path-1], depth=depth,
                           first_ms=first, last_ms=last, lifecycle_present=life is not None))
    need(set(matched) <= queued)
    need([totals[i] for i in (1,2,3)] ==
         [tx["ack_writes"],tx["pending_repeats"],tx["queue_deferrals"]])
    return dict(sha256=sha256(data).hexdigest(), events=events, distinct_wire_ids=len(seen))
