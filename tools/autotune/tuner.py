"""Offline tuning decisions for the G1 Mini. Reads recorded windows, prints decisions.
It has no device access and cannot apply a setting. Python standard library only.

  python tuner.py report  DATA          measures for every profile
  python tuner.py decide  DATA OBJECTIVE [--budget W] [--floor 0.9]
  python tuner.py plan                  test time needed for a given gain
"""
import argparse, json, math, sys
from collections import defaultdict
from statistics import NormalDist

Z = NormalDist().inv_cdf
CYCLE = 42                # one valid proof per 42 graphs on average
FACTORY_DISPLAY = 0.85    # factory cgminer and the old host multiply raw graphs by this. Display only
RESET_GRAPHS = 2.01       # graphs lost per watchdog reset, measured in July
CV_GRAPHS_600 = 0.0084    # spread of the raw graph rate over 10 minutes, resets included (July)
CV_POWER_600 = 0.0032     # spread of mean wall power over 10 minutes (December), same meter
SHARES_PER_HOUR = 125.0   # difficulty 1, installed profile
OBJECTIVES = ("performance", "efficiency", "balanced", "low_power", "power_budget")
# Envelope that has been established on this machine. Changing it is a separate review, not a tuning step.
LIMITS = dict(ddr_mhz=2100, second=315, vddr_mv=1480, vcore_mv=1060, resets_per_min=2.5, min_coverage=0.95, sensor_code=1951)
BASELINE = (2100, 315, 1480, 1060)
KEYS = ("ddr_mhz", "second", "vddr_mv", "vcore_mv")


def raw_rate_from_display(gps):
    """The only place the 0.85 is undone. Never apply it to counter data or to share-based rates."""
    return gps / FACTORY_DISPLAY


def key(w): return tuple(w["profile"][k] for k in KEYS)


def check(w):
    """Reject windows whose numbers cannot be what they claim to be."""
    T = w["seconds"]
    if not (isinstance(T, (int, float)) and math.isfinite(T) and T > 0): raise ValueError(w["name"] + ": bad duration")
    if not 0 < w["coverage"] <= 1: raise ValueError(w["name"] + ": bad coverage")
    for k in ("graphs", "resets", "unique_valid", "accepted_difficulty", "energy_wh", "energy_seconds"):
        v = w.get(k)
        if v is not None and not (isinstance(v, (int, float)) and math.isfinite(v) and v >= 0): raise ValueError(f"{w['name']}: bad {k}")
    if (w.get("energy_wh") is None) != (w.get("energy_seconds") is None): raise ValueError(w["name"] + ": energy needs its own duration")
    if w.get("energy_wh") == 0: raise ValueError(w["name"] + ": zero energy means missing, use null")
    if w["graphs"] is not None and w["graphs"] / (T * w["coverage"]) > 2.5: raise ValueError(w["name"] + ": impossible graph rate")
    return w


def measures(ws):
    """Pool windows of one profile. Every value is (estimate, standard error) or None when not recorded."""
    m = dict(windows=len(ws), seconds=sum(w["seconds"] for w in ws))
    m["coverage"] = sum(w["seconds"] * w["coverage"] for w in ws) / m["seconds"]
    g = [w for w in ws if w["graphs"] is not None]; Tg = sum(w["seconds"] * w["coverage"] for w in g)
    G = sum(w["graphs"] for w in g)
    m["graph_seconds"] = Tg
    m["raw_gps"] = (G / Tg, G / Tg * CV_GRAPHS_600 * math.sqrt(600 / Tg)) if Tg and G else None
    r = [w for w in g if w["resets"] is not None]; Tr = sum(w["seconds"] for w in r); N = sum(w["resets"] for w in r)
    m["resets_per_min"] = (60 * N / Tr, 60 * math.sqrt(N + .25) / Tr) if Tr else None
    Gr = sum(w["graphs"] for w in r)
    m["utilization"] = (Gr / (Gr + RESET_GRAPHS * N), None) if Gr else None            # time not lost to resets
    m["recovery_s"] = (RESET_GRAPHS * Tr / (Gr + RESET_GRAPHS * N), None) if Gr and N else None
    u = [w for w in ws if w["unique_valid"] is not None]; Tu = sum(w["seconds"] for w in u); U = sum(w["unique_valid"] for w in u)
    m["unique_per_h"] = (3600 * U / Tu, 3600 * math.sqrt(U) / Tu) if U else None
    m["effective_gps"] = (CYCLE * U / Tu, CYCLE * math.sqrt(U) / Tu) if U else None
    y = [w for w in u if w["graphs"]]; X = sum(w["graphs"] / w["coverage"] for w in y) / CYCLE; Uy = sum(w["unique_valid"] for w in y)
    m["yield"] = (Uy / X, math.sqrt(Uy) / X) if Uy else None
    a = [w for w in ws if w["accepted_difficulty"] is not None]; Ta = sum(w["seconds"] for w in a); A = sum(w["accepted_difficulty"] for w in a)
    m["credit_per_h"] = (3600 * A / Ta, 3600 * math.sqrt(A) / Ta) if A else None        # error assumes difficulty 1
    e = [w for w in ws if w["energy_wh"] is not None]; Te = sum(w["energy_seconds"] for w in e); E = sum(w["energy_wh"] for w in e)
    m["energy_seconds"] = Te
    m["watts"] = (3600 * E / Te, 3600 * E / Te * CV_POWER_600 * math.sqrt(600 / Te)) if Te else None
    ea = [w for w in e if w["accepted_difficulty"] is not None]; Ae = sum(w["accepted_difficulty"] for w in ea)
    if ea:                                                                              # scaled to the full credited window
        kwh = sum(w["energy_wh"] * w["seconds"] / w["energy_seconds"] for w in ea) / 1000
        m["credit_per_kwh"] = (Ae / kwh, math.sqrt(Ae) / kwh)
    else: m["credit_per_kwh"] = None
    ge = m["raw_gps"] and m["watts"]
    m["graphs_per_wh"] = (3600 * m["raw_gps"][0] / m["watts"][0], None) if ge else None
    c = [w["max_sensor_code"] for w in ws if w.get("max_sensor_code") is not None]; m["max_sensor_code"] = max(c) if c else None
    m["evidence"] = all(w.get("protections_ok") is True and w.get("profile_verified") is True for w in ws)
    return m


def log_ratio(a, b):
    return math.log(a[0] / b[0]), math.hypot(a[1] / a[0], b[1] / b[0])


def grouped(windows):
    by = defaultdict(list)
    for w in windows:
        check(w)
        if None not in key(w)[:2]: by[key(w)].append(w)
    return by


def profiles(windows): return {k: measures(v) for k, v in grouped(windows).items()}


def matched(a, b):
    """Windows of two profiles that share a test block. Two or more shared blocks make a matched comparison."""
    s = {w.get("block") for w in a} & {w.get("block") for w in b} - {None}
    return ([w for w in a if w.get("block") in s], [w for w in b if w.get("block") in s]) if len(s) >= 2 else None


def blocked(k, m, limits=LIMITS):
    """Reasons a profile may not be recommended, whatever its score."""
    out = [f"{n} {v} above the established {limits[n]}" if v is not None else f"{n} not recorded"
           for n, v in zip(KEYS, k) if v is None or v > limits[n]]
    if m["coverage"] < limits["min_coverage"]: out.append("coverage too low")
    if not m["resets_per_min"]: out.append("resets not recorded")
    elif m["resets_per_min"][0] > limits["resets_per_min"]: out.append("too many resets")
    if m["max_sensor_code"] is not None and m["max_sensor_code"] >= limits["sensor_code"]: out.append("reached the temperature stop")
    return out


def score(m, objective, floor=None, budget=None, base=None):
    """Log score difference to the baseline and its error, or the reason there is none."""
    if not m["raw_gps"]: return None, "no graph count"
    d, s = log_ratio(m["raw_gps"], base["raw_gps"])
    if objective == "performance": return (d, s), None
    if not m["watts"]: return None, "no wall energy recorded"
    p, q = log_ratio(m["watts"], base["watts"]) if base["watts"] else (None, None)
    if p is None: return None, "baseline has no wall energy"
    if objective == "efficiency": return (d - p, math.hypot(s, q)), None
    if objective == "balanced": return (d - p / 2, math.hypot(s, q / 2)), None
    if objective == "low_power":
        if d - 1.645 * s < math.log(floor): return None, f"may fall below {floor:.0%} of baseline speed"
        return (-p, q), None
    if m["watts"][0] + 1.645 * m["watts"][1] > budget: return None, f"may exceed {budget:g} W"
    return (d, s), None


def decide(windows, objective, budget=None, floor=0.9, alpha=0.05, min_seconds=1200, yield_margin=0.05, limits=LIMITS, incumbent=BASELINE):
    """Hold unless a profile is clearly better. Shares never pick a winner. They can only confirm or veto one.
    hold     keep the incumbent
    confirm  better on graphs (and energy), but the proof yield or live evidence is not yet good enough
    promote  better, yield not worse than yield_margin, and every window carries live protection evidence"""
    if objective not in OBJECTIVES: raise ValueError("unknown objective")
    if objective == "power_budget" and not (budget and budget > 0): raise ValueError("power_budget needs a budget in watts")
    by = grouped(windows)
    if incumbent not in by: raise ValueError("incumbent has no windows")
    P = {k: measures(v) for k, v in by.items()}; B = {}; pair = {}
    base = P[incumbent]; rows = {}; scored = {}
    incumbent_ok = True
    if objective == "power_budget":
        incumbent_ok = bool(base["watts"]) and base["watts"][0] + 1.645 * base["watts"][1] <= budget
    for k, m in P.items():
        if k == incumbent: continue
        why = blocked(k, m, limits)
        pair[k] = matched(by[k], by[incumbent])         # matched blocks, when present, replace the pooled history
        if pair[k]: m = P[k] = measures(pair[k][0]); B[k] = measures(pair[k][1])
        else: B[k] = base
        if m["graph_seconds"] < min_seconds or m["windows"] < 2: why.append("needs two windows and enough time")
        sc, no = score(m, objective, floor, budget, B[k])
        if no: why.append(no)
        rows[k] = dict(why=why, score=sc)
        if not why: scored[k] = sc
    z = Z(1 - alpha / max(1, len(scored)))
    wins = {k: s for k, s in scored.items() if s[0] - z * s[1] > 0} if incumbent_ok else scored
    result = dict(objective=objective, action="hold", profile=incumbent, candidates=rows, tested=len(scored),
                  incumbent_ok=incumbent_ok, reason="no profile is clearly better")
    if not scored: result["reason"] = "no other profile can be compared"
    if not incumbent_ok: result.update(action="hold", profile=None, reason="incumbent does not meet the budget and no profile is known to")
    if wins:
        k = max(wins, key=lambda k: wins[k][0]); m = P[k]; b = B[k]; need = []
        if m["yield"] and b["yield"]:
            d, s = log_ratio(m["yield"], b["yield"])
            if d + 1.645 * s < 0: need.append("proof yield is lower")
            elif d - 1.645 * s < math.log(1 - yield_margin): need.append("proof yield not yet known well enough")
        else: need.append("proof yield not recorded")
        if not pair[k]: need.append("two matched test blocks missing")
        if not m["evidence"]: need.append("live protection and profile evidence missing")
        result.update(action="confirm" if need else "promote", profile=k, gain=math.exp(wins[k][0]) - 1,
                      gain_low=math.exp(wins[k][0] - z * wins[k][1]) - 1, needs=need, reason="better on graphs" + ("" if objective == "performance" else " and energy"))
        if "proof yield is lower" in need: result.update(action="hold", profile=incumbent, reason="candidate loses proofs")
    return result


def dominated(P):
    """a is dominated by b only if b is clearly no worse on speed, resets and power and better on one. Missing power means unknown."""
    out = {}
    for a, x in P.items():
        for b, y in P.items():
            if a == b or not (x["raw_gps"] and y["raw_gps"] and x["resets_per_min"] and y["resets_per_min"]): continue
            d, s = log_ratio(y["raw_gps"], x["raw_gps"])
            r = y["resets_per_min"][0] - x["resets_per_min"][0]; t = math.hypot(x["resets_per_min"][1], y["resets_per_min"][1])
            if d > 0 and r < 0 and (d > 1.645 * s or -r > 1.645 * t):
                full = x["watts"] and y["watts"] and y["watts"][0] <= x["watts"][0]
                clear = d > 1.645 * s and -r > 1.645 * t
                out.setdefault(a, []).append((b, "speed and resets" if clear else "speed or resets", "including power" if full else "power unknown"))
    return out


def seconds_needed(gain, metric="graphs", alpha=0.05, power=0.8, shares_per_hour=SHARES_PER_HOUR):
    """Time per arm for a one-sided test to find a true gain with the given power."""
    d = math.log(1 + gain); zz = (Z(1 - alpha) + Z(power)) ** 2
    if metric == "shares": return 3600 * zz * (1 + 1 / (1 + gain)) / d ** 2 / shares_per_hour
    cv = CV_GRAPHS_600 if metric == "graphs" else math.hypot(CV_GRAPHS_600, CV_POWER_600)
    return 600 * 2 * zz * (cv / d) ** 2


def show(k): return "/".join("?" if v is None else str(v) for v in k)
def fmt(v, n=3): return "-" if v is None else f"{v[0]:.{n}f}" + (f"±{v[1]:.{n}f}" if v[1] else "")


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("command", choices=("report", "decide", "plan")); a.add_argument("data", nargs="?"); a.add_argument("objective", nargs="?", choices=OBJECTIVES)
    a.add_argument("--budget", type=float); a.add_argument("--floor", type=float, default=0.9); a.add_argument("--json", action="store_true")
    x = a.parse_args()
    if x.command == "plan":
        print("gain   graphs per arm   graphs+energy per arm   shares per arm (hours)")
        for g in (.01, .02, .05, .10): print(f"{g:4.0%} " + "".join(f"{seconds_needed(g, m) / 3600:18.2f}" for m in ("graphs", "energy", "shares")))
        return
    if not x.data: a.error("DATA is required")
    with open(x.data, encoding="utf-8") as f: W = json.load(f)["windows"]
    if x.command == "report":
        P = profiles(W); D = dominated(P)
        print("DDR/second/Vddr/Vcore | windows | hours | raw graphs/s | resets/min | utilization | effective graphs/s | yield | credit/h | W | credit/kWh | limits | dominated by")
        for k, m in sorted(P.items(), key=lambda q: [v or 0 for v in q[0]]):
            print(" | ".join([show(k), str(m["windows"]), f"{m['seconds'] / 3600:.2f}", fmt(m["raw_gps"], 4), fmt(m["resets_per_min"], 2), fmt(m["utilization"]), fmt(m["effective_gps"], 2),
                              fmt(m["yield"], 2), fmt(m["credit_per_h"], 0), fmt(m["watts"], 1), fmt(m["credit_per_kwh"], 0), "; ".join(blocked(k, m)) or "ok",
                              "; ".join(f"{show(b)} on {c}, {f}" for b, c, f in D.get(k, []) if b == BASELINE) or "-"]))
        return
    if not x.objective: a.error("OBJECTIVE is required")
    r = decide(W, x.objective, x.budget, x.floor)
    if x.json:
        r["candidates"] = {show(k): v for k, v in r["candidates"].items()}; r["profile"] = r["profile"] and show(r["profile"]); print(json.dumps(r, indent=1)); return
    print(f"{x.objective}: {r['action'].upper()} {show(r['profile']) if r['profile'] else ''}  ({r['reason']}, {r['tested']} compared)")
    if "gain" in r: print(f"  gain {r['gain']:+.1%}, at least {r['gain_low']:+.1%}. Still needed: {', '.join(r['needs']) or 'nothing'}")
    for k, v in r["candidates"].items(): print("  ", show(k), f"{math.exp(v['score'][0]) - 1:+.2%} ± {v['score'][1]:.2%}" if v["score"] else "", "; ".join(v["why"]))


if __name__ == "__main__": main()
