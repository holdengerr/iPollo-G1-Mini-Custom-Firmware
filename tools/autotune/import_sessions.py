"""Turn native ARM session folders into windows for tuner.py. Offline, reads files only.

  python import_sessions.py EXPERIMENT.json OUT.json
  python import_sessions.py --check SESSION_DIR...      whole sessions, no settling cut

EXPERIMENT.json: {"settle_s": 600, "window_s": 1800, "sessions": [{"dir": "native-...", "block": 1, "profile": {"ddr_mhz": 2100, "second": 315, "vddr_mv": 1480, "vcore_mv": 1060}}]}
Anything a session did not record becomes null, never zero. Damaged or cut-off records raise an error.
"""
import csv, glob, hashlib, json, math, os, re, sys

RAW_PROFILE = {"ddr_mhz": 2100, "second": 315, "vddr_mv": 1480, "vcore_mv": 1060}
RPM, CODE_MAX, GAP = (4000, 12000), 1850, 3.0        # the session runner's own stop limits


def rows(path, n):
    """Lines of n integers. A file that is absent gives None."""
    if not os.path.exists(path): return None
    out = [l.split() for l in open(path, encoding="ascii")]
    if any(len(r) != n for r in out): raise ValueError(path + ": damaged row")
    return out


def steps(d, lo, hi):
    """Good intervals between neighbouring counter readings inside [lo, hi] seconds: (seconds, graphs, resets or None)."""
    G = rows(d + "/graphs", 8)
    if not G: return None
    G = [[int(x) for x in r] for r in G]
    if len({r[0] for r in G}) != 1: raise ValueError(d + ": more than one miner process in graphs")
    N = rows(d + "/recoveries", 6)
    if N is not None:
        N = [[int(x) for x in r] for r in N]
        if [(r[0], r[1], r[5]) for r in N] != [(r[0], r[1], r[7]) for r in G]: raise ValueError(d + ": recoveries do not match graphs")
    out = []
    for i in range(len(G) - 1):
        a, b = G[i], G[i + 1]; ta, tb = (a[1] + a[7]) / 2000, (b[1] + b[7]) / 2000; dt = tb - ta
        if ta < lo or tb > hi: continue
        ok = 0 < dt <= GAP and max(a[7] - a[1], b[7] - b[1]) <= 50 and b[3] >= a[3] and abs(b[2] - a[2] - 999 * dt) <= 50
        if N and ok: ok = N[i][2] == N[i][4] and N[i + 1][2] == N[i + 1][4] and N[i + 1][2] >= N[i][2]
        if ok: out.append((dt, b[3] - a[3], N[i + 1][2] - N[i][2] if N else None))
    return out


def clock_offset(d):
    """Meter clock minus miner uptime, as the range allowed by every status reading."""
    p = d + "/status.txt"
    if not os.path.exists(p): return None
    B = re.findall(r"^start=(\d+)\nup=([\d.]+)\n(?:(?!^start=).)*?^end=(\d+)", open(p, encoding="utf-8", errors="replace").read(), re.M | re.S)
    if not B: return None
    lo = max(int(a) / 1000 - float(t) - .01 for a, t, _ in B); hi = min(int(b) / 1000 - float(t) for _, t, b in B)
    if lo > hi: raise ValueError(d + ": meter and miner clocks do not agree")
    return lo, hi


def energy(d, lo, hi):
    """Meter total between its first and last change inside the window, or a reason."""
    off = clock_offset(d); p = d + "/power.csv"
    if not off or not os.path.exists(p): return None, "no meter record"
    R = [r for r in csv.DictReader(open(p, encoding="utf-8"))]
    P = [(float(r["unix_s"]), float(r["watts"]), float(r["wh_total"])) for r in R if r.get("watts") and r.get("wh_total")]
    P = [r for r in P if lo + off[1] <= r[0] <= hi + off[0]]
    if any(b[2] < a[2] for a, b in zip(P, P[1:])): raise ValueError(d + ": meter total went backwards")
    if len(P) < 2 or any(b[0] - a[0] > 10 for a, b in zip(P, P[1:])): return None, "meter record has gaps"
    c = [i for i in range(1, len(P)) if P[i][2] > P[i - 1][2]]
    if len(c) < 2: return None, "meter total barely moved"
    a, b = P[c[0]], P[c[-1]]; wh, s = b[2] - a[2], b[0] - a[0]
    if s < .9 * (hi - lo): return None, "meter covers too little of the window"
    mean = sum((y[0] - x[0]) * (x[1] + y[1]) / 2 for x, y in zip(P[c[0]:c[-1]], P[c[0] + 1:c[-1] + 1])) / s
    return (round(wh, 3), round(s, 1)), f"power samples {mean / (3600 * wh / s) - 1:+.1%} against the meter total"


def proofs(d, stem, s, lo, hi, whole):
    """Verified proofs, accepted shares and their difficulty, by the time each proof arrived."""
    p = stem + ".events"
    if not os.path.exists(p): return (s["frames"] - s["duplicates"], s["accepted"], s.get("difficulty")) if whole else (None, None, None)
    E = list(csv.DictReader(open(p, encoding="ascii")))
    if any(int(e["session"]) != s["session"] or int(e["sequence"]) != i for i, e in enumerate(E, 1)) or not E or E[-1]["event"] != "end_dropped_rows":
        raise ValueError(p + ": incomplete event record")
    if int(E[-1]["value"]): return None, None, None                       # events were lost, so counts are not complete
    at = {e["proof"]: int(e["monotonic_ns"]) / 1e9 for e in E if e["event"] == "received"}
    good = {e["proof"] for e in E if e["event"] == "ledger_row"} & {e["proof"] for e in E if e["event"] == "verified"}
    good = {k for k in good if lo <= at[k] <= hi}
    acc = [int(e["value"]) for e in E if e["event"] == "accepted" and lo <= at[e["proof"]] <= hi]
    if sum(e["event"] == "accepted" for e in E) != s["accepted"]: raise ValueError(p + ": accepted shares do not match the summary")
    return len(good), len(acc), sum(acc)


def protections(d, s, stem, lo, hi):
    """(True, False or None), highest and mean sensor code. None means the records cannot show it."""
    O = rows(d + "/observations", 11)
    if not O: return None, None, None, None
    A = [r for r in O if r[1] == "active" and lo <= int(r[0]) <= hi]
    if not A: return None, None, None, None
    code = [int(r[8]) for r in A]; rpm = [int(x) for r in A for x in r[2:6]]; t = [int(r[0]) for r in A]
    seen = t[0] - lo <= GAP + 1 and hi - t[-1] <= GAP + 1 and all(b - a <= GAP + 1 for a, b in zip(t, t[1:]))
    ev = open(stem + ".events", encoding="ascii").read() if os.path.exists(stem + ".events") else ""
    clean = s["exit"] == 0 or s["exit"] == 71 and ",release_seen," in ev
    bad = max(code) >= CODE_MAX or min(code) <= 0 or min(rpm) < RPM[0] or max(rpm) > RPM[1] or s["signal"] or os.path.exists(d + "/faults")
    st = open(d + "/status.txt", encoding="utf-8", errors="replace").read() if os.path.exists(d + "/status.txt") else ""
    if re.search(r'"last_stop":"[^"]+"|"fan_fault":true|"state":"FAULT"', st): bad = True
    return (False if bad else True if seen and clean and st else None), max(code), round(sum(code) / len(code)), round(sum(rpm) / len(rpm))


def verified_profile(d, want, lo, hi):
    """clocks: 'uptime_ms ddr_word second_word app_crc' per line. True only with a match before, during and after."""
    C = rows(d + "/clocks", 4)
    if not C: return None
    C = [[int(x, 0) for x in r] for r in C]; t = [r[0] / 1000 for r in C]
    if any(r[1] * 12 != want["ddr_mhz"] or r[2] != want["second"] for r in C) or len({r[3] for r in C}) != 1: return False
    return True if t[0] <= lo and t[-1] >= hi and sum(lo < x < hi for x in t) >= max(1, (hi - lo) // 60) else None


def load(d, profile=None, block=None, settle_s=0, window_s=None):
    d = d.rstrip("/\\"); J = glob.glob(d + "/tuned-*.json")
    if len(J) != 1: raise ValueError(d + ": needs exactly one session summary")
    s = json.load(open(J[0], encoding="ascii")); stem = J[0][:-5]; name = os.path.basename(d); profile = profile or RAW_PROFILE
    if os.path.basename(stem) != f"tuned-{s['session']:08x}": raise ValueError(d + ": summary belongs to another session")
    lo, hi = s["first_dispatch_ns"] / 1e9 + settle_s, s["end_ns"] / 1e9
    if window_s:
        if hi - lo < window_s: raise ValueError(f"{name}: only {hi - lo:.0f} s after settling, {window_s} wanted")
        hi = lo + window_s
    if hi <= lo: raise ValueError(name + ": session ends before settling does")
    whole = not settle_s and not window_s; S = steps(d, lo, hi); T = hi - lo
    cov = sum(x[0] for x in S) if S else 0; E, why = energy(d, lo, hi); u, n, diff = proofs(d, stem, s, lo, hi, whole)
    ok, top, mean, rpm = protections(d, s, stem, lo, hi)
    note = [why] if why else []
    if not S: note.append("no graph counter record")
    elif S[0][2] is None: note.append("resets not recorded")
    if s["crc_bad"] or s["discarded_bytes"] or s["partial"]: note.append(f"serial link: {s['crc_bad']} bad checksums, {s['discarded_bytes']} bytes dropped")
    return dict(name=name + (f" block {block}" if block is not None else ""), profile=profile, block=block, start=round(lo, 3), seconds=round(T, 3), coverage=round(min(1, cov / T), 4) if S else 1.0,
                graphs=sum(x[1] for x in S) if S else None, graphs_source="counter" if S else None, resets=sum(x[2] for x in S) if S and S[0][2] is not None else None,
                unique_valid=u, accepted=n, accepted_difficulty=diff, energy_wh=E and E[0], energy_seconds=E and E[1], max_sensor_code=top, mean_sensor_code=mean, mean_fan_rpm=rpm,
                rejected=s["rejected_incl_stale"], stale=s["stale"], unanswered=s["unknown"], duplicates=s["duplicates"], protections_ok=ok, profile_verified=verified_profile(d, profile, lo, hi),
                settle_s=settle_s, note="; ".join(note), source=f"{name} {hashlib.sha256(open(d + '/graphs', 'rb').read()).hexdigest()[:16] if S else s['session']}")


def main():
    if len(sys.argv) > 2 and sys.argv[1] == "--check":
        for d in sys.argv[2:]:
            for k, v in load(d).items(): print(f"{k}: {'not recorded' if v is None else v}")
        return
    if len(sys.argv) != 3: sys.exit(__doc__)
    root = os.path.dirname(os.path.abspath(sys.argv[1])); X = json.load(open(sys.argv[1], encoding="utf-8"))
    W = [load(os.path.join(root, s["dir"]), s["profile"], s.get("block"), s.get("settle_s", X.get("settle_s", 0)), s.get("window_s", X.get("window_s"))) for s in X["sessions"]]
    with open(sys.argv[2], "x", encoding="utf-8", newline="\n") as f: json.dump(dict(schema="g1-operating-points-1", windows=W), f, indent=1)
    print(f"{len(W)} windows written")


if __name__ == "__main__": main()
