"""Replay the archived July runs through the engine. Offline, no device access. Usage: python replay.py"""
import json, math, os, random, sys
import tuner as t
W = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "operating_points.json")))["windows"]
July = [w for w in W if w.get("blocks60") and w["profile"]["ddr_mhz"] < 2200]
random.seed(4); sys.stdout.reconfigure(encoding="utf-8")

print("1. Host display average / 0.85 against the hardware counter")
d = [w["display_gps"] / t.FACTORY_DISPLAY / (w["graphs"] / w["seconds"] / w["coverage"]) - 1 for w in July]
print(f"   {len(d)} runs, mean {sum(d) / len(d):+.2%}, range {min(d):+.2%} to {max(d):+.2%}")

print("2. No-change test: neighbouring blocks of the same run, same setting. Any 'better' is false")
def halves(minutes):
    for w in July:
        b = w["blocks60"]
        for i in range(0, len(b) - 2 * minutes + 1, 2 * minutes): yield b[i:i + minutes], b[i + minutes:i + 2 * minutes]
def rate(b): s = sum(x[0] for x in b); g = sum(x[1] for x in b); return g / s, g / s * t.CV_GRAPHS_600 * math.sqrt(600 / s)
for m in (5, 10, 15):
    P = list(halves(m)); f = sum(abs(x[0]) > 1.645 * x[1] for x in (t.log_ratio(rate(a), rate(b)) for a, b in P))
    print(f"   {m:2} min blocks: {f} of {2 * len(P)} one-sided tests false, {f / 2 / len(P):.1%} (target 5%)")

print("3. Real noise with a gain added: how often the planned test finds it")
pool = [b for w in July if w["profile"]["ddr_mhz"] == 2100 for b in [w["blocks60"]]]
def draw(n):           # contiguous 5-minute pieces keep short-term correlation
    out = []
    while len(out) < n: r = random.choice(pool); i = random.randrange(len(r) - 5); out += r[i:i + 5]
    return out[:n]
for g in (0, .01, .02, .05):
    n = max(10, math.ceil(t.seconds_needed(g or .01) / 60)); k = 0
    for _ in range(2000):
        a, b = rate(draw(n)), rate(draw(n)); a = (a[0] * (1 + g), a[1] * (1 + g)); x = t.log_ratio(a, b); k += x[0] > 1.645 * x[1]
    print(f"   true gain {g:3.0%}, {n:3} min per arm: found {k / 2000:.0%}")

print("4. Would shares alone have misled? Choose on the first ten July runs, then look at the later matched runs")
first = [w for w in July if w["name"].startswith(("sweep", "fallback"))]; later = [w for w in July if w["name"].startswith(("matched", "confirm"))]
A, B = t.profiles(first), t.profiles(later)
pick = max(A, key=lambda k: A[k]["credit_per_h"][0]); gpick = max(A, key=lambda k: A[k]["raw_gps"][0])
print("   most shares first:", t.show(pick), " most graphs first:", t.show(gpick))
for k in A: print("   ", t.show(k), "first: shares/h", t.fmt(A[k]["credit_per_h"], 0), "graphs/s", t.fmt(A[k]["raw_gps"], 4), "| later:", "shares/h " + t.fmt(B[k]["credit_per_h"], 0) + " graphs/s " + t.fmt(B[k]["raw_gps"], 4) + " resets/min " + t.fmt(B[k]["resets_per_min"], 2) if k in B else "not run")
wide = dict(t.LIMITS, ddr_mhz=2112, second=316)
r = t.decide(first, "performance", limits=wide); print("   engine on the first ten, limits widened to include 2112:", r["action"], t.show(r["profile"]))
r = t.decide(July, "performance", limits=wide); print("   engine on all 19, limits widened:", r["action"], t.show(r["profile"]))

print("5. Shares alone: chance that the better of two equal settings looks at least 5 % better after 30 minutes")
mu = t.SHARES_PER_HOUR / 2; po = lambda: random.gauss(mu, math.sqrt(mu))
print(f"   {sum(max(a, b) / min(a, b) >= 1.05 for a, b in ((po(), po()) for _ in range(20000))) / 20000:.0%}")

print("6. Wall power each slower profile must beat to match the installed one on graphs per Wh (not a measurement)")
P = t.profiles(W); b = P[t.BASELINE]
for k, m in sorted(P.items(), key=lambda q: q[0][0]):
    if k != t.BASELINE and m["raw_gps"] and k[0] < 2100: print("   ", t.show(k), f"speed {m['raw_gps'][0] / b['raw_gps'][0] - 1:+.1%}, must draw under {b['watts'][0] * m['raw_gps'][0] / b['raw_gps'][0]:.1f} W")
