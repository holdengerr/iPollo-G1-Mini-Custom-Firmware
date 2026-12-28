"""How often is the engine wrong? Uses real July minutes, shuffled in five-minute pieces, with known changes added. Offline."""
import json, math, os, random, sys
import tuner as t
sys.stdout.reconfigure(encoding="utf-8"); random.seed(9)
with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "operating_points.json"), encoding="utf-8") as f: W = json.load(f)["windows"]
runs = [w["blocks60"] for w in W if w.get("blocks60") and w["profile"]["ddr_mhz"] < 2200]
base = [w["blocks60"] for w in W if w.get("blocks60") and w["profile"]["ddr_mhz"] == 2100]
def log(a, b): return t.log_ratio(a, b)
def rate(b, old=False):
    s, g, n = (sum(x[i] for x in b) for i in range(3)); return g / s, g / s * (t.CV_GRAPHS_600 * math.sqrt(600 / s) if old else t.graph_error(g, n, s))
def draw(minutes, gain=0.):
    o = []
    while len(o) < minutes: r = random.choice(base); i = random.randrange(len(r) - 5); o += r[i:i + 5]
    return [(x[0], x[1] * (1 + gain), x[2]) for x in o[:minutes]]
pct = lambda k, n: f"{k / n:5.1%}"

print("1. Real neighbouring blocks, no change. One-sided test, target 5%. Every starting minute is used, because one fixed split is luck")
for m in (5, 10, 15):
    for old in (True, False):
        H = []
        for b in runs:
            z = [log(rate(b[i:i + m], old), rate(b[i + m:i + 2 * m], old)) for i in range(len(b) - 2 * m + 1)]
            if z: H.append((sum(abs(d) > 1.645 * s for d, s in z) / 2, len(z)))
        f = lambda K: sum(x[0] for x in K) / sum(x[1] for x in K); q = sorted(f(random.choices(H, k=len(H))) for _ in range(2000))
        print(f"   {m:2} min, {'fixed error      ' if old else 'reset-count error'}: {f(H):.1%}, 95% range {q[50]:.1%} to {q[1949]:.1%}")
q = sorted(sum(random.random() < .1 for _ in range(63)) / 126 for _ in range(4000)); print(f"   a true 5% seen through 63 separate pairs, as in replay.py, ranges from {q[100]:.1%} to {q[3899]:.1%}")
N = 4000
print("2. No real change, simulated tests from real minutes (30 minutes per block)")
def path(K, gain):
    A = []; B = []; out = []
    for _ in range(K): A += draw(60); B += draw(60, gain); out.append(log(rate(B), rate(A)))
    return out
paths = [path(4, 0.) for _ in range(N)]; c = t.obf(4)
print("   one check at the end:           ", pct(sum(p[-1][0] > 1.645 * p[-1][1] for p in paths), N))
print("   checked after each of 4 groups: ", pct(sum(any(d > 1.645 * s for d, s in p) for p in paths), N))
print("   same, with planned looks:       ", pct(sum(any(d > c * math.sqrt(4 / (i + 1)) * s for i, (d, s) in enumerate(p)) for p in paths), N))
R = []
for _ in range(N): a = rate(draw(60)); R.append(max((lambda q: q[0] / q[1])(log(rate(draw(60)), a)) for _ in range(4)))
print("   best of 4 candidates, uncorrected:", pct(sum(r > 1.645 for r in R), N), " corrected:", pct(sum(r > t.Z(1 - .05 / 4) for r in R), N))
print("3. Speed drifting up 1% an hour, no real change, four 30-minute blocks with 10 minutes between")
def drift(order):
    q = {"A": [], "B": []}
    for i, x in enumerate(order): q[x] += [(m[0], m[1] * (1 + .01 * (40 * i + j) / 60), m[2]) for j, m in enumerate(draw(30))]
    return log(rate(q["B"]), rate(q["A"]))
for o in ("AABB", "ABAB", "ABBA"): print(f"   {o}:", pct(sum(d > 1.645 * s for d, s in (drift(o) for _ in range(N))), N))
print("4. Choosing the best of 5 equal settings from 30-minute history, then")
A = B = 0; g1 = []
for _ in range(N):
    h = [rate(draw(30)) for _ in range(5)]; a = rate(draw(30)); i = max(range(5), key=lambda i: h[i][0]); d, s = log(h[i], a); A += d > 1.645 * s; g1.append(d); d, s = log(rate(draw(60)), rate(draw(60))); B += d > 1.645 * s
print("   judging it on the same history:", pct(A, N), f"false, apparent gain {sum(g1) / N:+.1%}   on fresh blocks:", pct(B, N))
print("5. Adaptive test: groups of A B B A (30-minute blocks), up to 4 groups, stop on a win or when a 1% gain is ruled out")
for g in (0, .005, .01, .02, .05, -.02):
    win = stop = 0; use = 0
    for p in (paths[:2000] if not g else (path(4, g) for _ in range(1000))):
        for i, (d, s) in enumerate(p):
            if d > c * math.sqrt(4 / (i + 1)) * s: win += 1; break
            if d + 1.645 * s < math.log(1.01): stop += 1; break
        use += 2 * (i + 1)
    n = 2000 if not g else 1000; print(f"   true change {g:+5.1%}: called better {pct(win, n)}, ruled out early {pct(stop, n)}, mean mining {use / n:.1f} h, most 8 h")
print("6. Smallest change four 30-minute blocks can find 80% of the time")
e = math.sqrt(2) * t.graph_error(1.665 * 3600, 90, 3600); q = math.sqrt(2) * t.CV_POWER_600 * math.sqrt(600 / 3600); z = 1.645 + .8416
print(f"   speed {z * e:.1%}, power {z * q:.1%}, graphs per Wh {z * math.hypot(e, q):.1%}, speed between resets {z * math.sqrt(2) * math.sqrt(t.RESET_VAR * 90 + .5) / 5994:.2%}, resets {z * math.sqrt(2 / 90):.0%}, proofs or shares {z * math.sqrt(2 / 122):.0%}")
