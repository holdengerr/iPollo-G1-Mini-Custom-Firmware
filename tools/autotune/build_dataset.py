"""Build operating_points.json from archived runs. Read only, offline.
Usage: python -B build_dataset.py PROJECT_OUTPUTS_DIR"""
import csv, glob, hashlib, json, os, sys
OUT = sys.argv[1] if len(sys.argv) > 1 else "."
JULY = OUT + "/core-clock-experiment/live-results/"
num = lambda x: int(float(x))
prof = lambda ddr, second, vddr, vcore: dict(ddr_mhz=ddr, second=second, vddr_mv=vddr, vcore_mv=vcore)
sha = lambda p: hashlib.sha256(open(p, "rb").read()).hexdigest()[:16]
W = []

def add(name, profile, seconds, source, **k):
    w = dict(name=name, profile=profile, seconds=round(seconds, 1), coverage=1.0, graphs=None, graphs_source=None,
             resets=None, unique_valid=None, accepted_difficulty=None, energy_wh=None, energy_seconds=None,
             protections_ok=None, profile_verified=None, note="", source=source)
    w.update(k); W.append(w)

# July: raw graph counter, resets, shares. The power column is zero in every row, so energy stays missing.
yields = {}   # unique valid frames, recovered from the host average (research PR 41)
for l in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "july_unique.csv")).read().split():
    a, b = l.split(","); yields[a] = int(b)
for p in sorted(glob.glob(JULY + "*.csv")):
    allrows = list(csv.DictReader(open(p)))
    if not allrows or "work_counter" not in allrows[0]: continue
    hot = allrows[-1]["primary"] == "184"
    R = [r for r in allrows if r["primary"] == "184"] if hot else [r for r in allrows if r["phase"] == "measure"]
    if len(R) < (2 if hot else 250): continue
    g = cov = 0.; rs = 0; blocks = []; b = [0., 0., 0]
    for x, y in zip(R, R[1:]):
        dt = float(y["epoch"]) - float(x["epoch"]); dw = num(y["work_counter"]) - num(x["work_counter"]); dr = num(y["core_resets"]) - num(x["core_resets"])
        good = 0 <= dw < 3 * dt + 3 and dt < 60
        if 0 <= dr <= 50: rs += dr
        if good: g += dw; cov += dt; b[0] += dt; b[1] += dw; b[2] += max(0, min(dr, 5))
        if b[0] >= 60: blocks.append([round(b[0], 2), int(b[1]), b[2]]); b = [0., 0., 0]
    T = float(R[-1]["epoch"]) - float(R[0]["epoch"]); d = lambda k: num(R[-1][k]) - num(R[0][k])
    name = os.path.basename(p)[:-4]; vddr = num(name[-4:]) if hot else 1480
    disp = [float(r["estats_gps"]) for r in R if float(r["estats_gps"] or 0) > 0]
    add(name, prof(num(R[0]["primary"]) * 12, num(R[0]["secondary"]), vddr, 1060), T, f"core-clock-experiment/live-results/{name}.csv {sha(p)}",
        coverage=round(cov / T, 4), graphs=int(g), graphs_source="counter", resets=rs, unique_valid=yields.get(name),
        accepted_difficulty=d("accepted"), display_gps=round(disp[-1], 4) if disp else None, blocks60=blocks,
        note="Difficulty not recorded, one per share assumed. Power column all zero, so energy is missing. Temperature and rail gaps." + (" Hang storm." if hot else ""))

# June and August host status files: graph rate only as the host's display average (raw x 0.85)
best = {}
for g in ("fixed-ddr-runs/**/*.json", "*.json", "known-good/**/*.json", "live-diagnostics/**/*.json", "field-support/**/*.json", "../Custom Miner/outputs/**/*.json"):
    for p in glob.glob(OUT + "/" + g, recursive=True):
        try: d = json.load(open(p, encoding="utf-8-sig"))
        except Exception: continue
        if isinstance(d, dict) and d.get("started_at") and d.get("uptime_seconds", 0) >= 1100 and "uart_result_frames" in d:
            k = d["started_at"]
            if k not in best or d["uptime_seconds"] > best[k][0]["uptime_seconds"]: best[k] = (d, p)
for k, (d, p) in sorted(best.items()):
    s = [x.get("raw") for x in d.get("mcu_ddr_samples") or []]; by = d.get("accepted_by_ddr") or {}
    mixed = len(set(s)) > 1 or len(by) > 1
    raw = d.get("cgminer_estats_progress_sum"); src = "display_average" if raw else None
    if not raw:
        v = [int(x["result_b6_b7"], 16) for x in d.get("cmd04_event_samples") or [] if x.get("result_b6_b7")]
        if len(v) >= 40: raw = sum(v) / len(v); src = "display_samples"
    T = d["uptime_seconds"]; ddr = d["mcu_ddr_effective_mhz"]; ddr = int(ddr)
    known = ddr == 2100
    add(k, prof(None if mixed else ddr, None if mixed else int(d["mcu_ddr_derived_raw"]), 1480 if known else None, 1060 if known else None), T,
        f"{os.path.basename(p)} {sha(p)}", graphs=round(raw / 120 * T) if raw and not mixed else None, graphs_source=src if not mixed else None,
        unique_valid=(d["uart_result_frames"] - d["duplicate_result_frames"]) if src and not mixed else None,
        accepted_difficulty=d["accepted"] * int(float(d.get("last_difficulty") or 1)), display_gps=d.get("cgminer_estats_hashrate"),
        note=("Clock changed during the run, so it belongs to no single profile. " if mixed else "") + "Resets not recorded (the field reads 0)." + ("" if known else " Voltages not recorded."))

# August matched hours: shares only
for mhz, second, vd, vc, T, a in ((1872, 280, 1300, 1080, 3614.27, 125), (2100, 315, 1480, 1060, 3611.34, 123)):
    add(f"beta-hour-{mhz}", prof(mhz, second, vd, vc), T, "beta-hour-analysis/REPORT.md", accepted_difficulty=a, note="No graph count or energy recorded.")
# December: whole-machine energy, always at the installed profile
base = prof(2100, 315, 1480, 1060)
for n, T, a, mt, wh in (("dec23-B-G", 5651, 214, 5649.81, 160.300), ("dec23-G-Z", 7265, 266, 7268.20, 205.675),
                        ("dec23-Z-AC", 2940, 107, 2939.08, 83.366), ("dec23-AC-AD", 3654, 134, 3652.84, 103.612)):
    add(n, base, T, "commission-energy-*/RESULT.md", accepted_difficulty=a, energy_wh=wh, energy_seconds=mt, note="No graph count.")
for d in sorted(glob.glob(OUT + "/native-*")):
    J = glob.glob(d + "/tuned-*.json")
    if not J or not all(os.path.exists(d + x) for x in ("/graphs", "/power.csv")): continue
    G = [l.split() for l in open(d + "/graphs")]; G = [[int(x, 0) for x in r] for r in G if len(r) == 8]
    if len({r[0] for r in G}) != 1: continue
    s = json.load(open(J[0])); g = G[-1][3] - G[0][3]; T = (G[-1][7] - G[0][1]) / 1000
    P = [(float(r["unix_s"]), float(r["watts"]), float(r["wh_total"])) for r in csv.DictReader(open(d + "/power.csv"))]
    hi = [r for r in P if r[1] > 80][10:-3]     # steady part, meter counter updates about every 5 s
    add(os.path.basename(d), base, T, f"{os.path.basename(d)} {sha(d + '/graphs')}", graphs=g, graphs_source="counter", unique_valid=s["frames"] - s["duplicates"],
        accepted_difficulty=s["difficulty"] if "difficulty" in s else s["accepted"], energy_wh=round(hi[-1][2] - hi[0][2], 3), energy_seconds=round(hi[-1][0] - hi[0][0], 1),
        note="Two to four minute window. Energy covers the steady part only.")
json.dump(dict(schema="g1-operating-points-1", windows=W), open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "operating_points.json"), "w", newline="\n"), indent=1)
for w in W: print(w["name"][:28].ljust(28), list(w["profile"].values()), round(w["seconds"]), "graphs", w["graphs"], w["graphs_source"], "resets", w["resets"], "uniq", w["unique_valid"], "acc", w["accepted_difficulty"], "Wh", w["energy_wh"], w["energy_seconds"])
