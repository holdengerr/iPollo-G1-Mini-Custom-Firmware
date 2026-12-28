"""Synthetic sessions in the native runner's format, whole and damaged. No physical result."""
import json, os, random, subprocess, sys, tempfile, unittest, warnings
import import_sessions as m, tuner as t
HERE = os.path.dirname(os.path.abspath(__file__)); HIGH = dict(m.RAW_PROFILE); LOW = dict(HIGH, second=300)
def session(d, sid, t0, secs, prof=HIGH, watts=102.0, seed=1, clocks=True):
    os.makedirs(d); r = random.Random(seed); g = n = 0; frac = 0.; G = []; N = []; O = []; C = []; E = []; P = []; k = 0; wh = 1000.; seq = 0; off = 1.79e9
    def ev(at, name, proof=0, value=0):
        nonlocal seq; seq += 1; E.append(f"{sid},{seq},{int(at * 1e9)},{name},1,1,{proof},0,{value}")
    for i in range(int(secs) - 1):
        u = t0 + 1 + i; ms = int(u * 1000); tick = int((u - t0) * 999); hit = r.random() < 1.5 / 60; n += hit; frac += 1.717 - 2.01 * hit
        while frac >= 1: g += 1; frac -= 1
        G.append(f"77 {ms} {tick} {g} 0 5 {tick + 2} {ms + 2}"); N.append(f"77 {ms} {n} 0 {n} {ms + 2}"); O.append(f"{int(u)} active 4500 4500 4500 4500 1 1 1500 1 1")
        if clocks and i % 30 == 0: C.append(f"{ms} 0xaf {hex(prof['second'])} 0xffbefa6b")
        if i % 30 == 29:
            k += 1; ev(u, "received", k); ev(u, "verified", k, 1); ev(u, "ledger_row", k); ev(u, "accepted", k, 1)
    if clocks: C.append(f"{int((t0 + secs) * 1000)} 0xaf {hex(prof['second'])} 0xffbefa6b")
    end = t0 + secs; ev(end, "release_seen", 0, 71); ev(end, "end_dropped_rows")
    for i in range(int(secs) + 20):
        if i % 5 == 0: wh_seen = wh
        P.append(f"{off + t0 - 10 + i:.3f},{watts},{wh_seen:.4f},True"); wh += watts / 3600
    s = dict(session=sid, exit=71, signal=0, first_dispatch_ns=int(t0 * 1e9), end_ns=int(end * 1e9), frames=k, duplicates=0, accepted=k, difficulty=k, rejected_incl_stale=0, stale=0, unknown=0, crc_bad=0, discarded_bytes=0, partial=0)
    w = lambda f, L: open(os.path.join(d, f), "w", newline="\n").write("\n".join(L) + "\n")
    w("graphs", G); w("recoveries", N); w("observations", O); w(f"tuned-{sid:08x}.events", ["session,sequence,monotonic_ns,event,generation,assignment,proof,request,value"] + E); w(f"tuned-{sid:08x}.json", [json.dumps(s)])
    w("power.csv", ["unix_s,watts,wh_total,output"] + P); w("status.txt", [f"start={int((off + u) * 1000)}\nup={u:.2f}\n{{}}\n\nend={int((off + u) * 1000) + 60}" for u in (t0, t0 + secs / 2)])
    if clocks: w("clocks", C)
def cut(d, f, fn):
    p = os.path.join(d, f); L = open(p).read().splitlines(); L = fn(L); open(p, "w", newline="\n").write("\n".join(L) + "\n")
class T(unittest.TestCase):
    def setUp(self): self.t = tempfile.TemporaryDirectory(); self.d = os.path.join(self.t.name, "a")
    def tearDown(self): self.t.cleanup()
    def test_four_blocks_need_no_manual_work(self):
        x = dict(settle_s=600, window_s=1800, sessions=[])
        for i, (p, b, w) in enumerate(((HIGH, 1, 102.), (LOW, 1, 97.), (LOW, 2, 97.), (HIGH, 2, 102.))):
            session(os.path.join(self.t.name, f"s{i}"), 100 + i, 5000 + 3000 * i, 2420, p, w, i); x["sessions"].append(dict(dir=f"s{i}", block=b, profile=p))
        e, o = os.path.join(self.t.name, "e.json"), os.path.join(self.t.name, "o.json"); json.dump(x, open(e, "w"))
        subprocess.run([sys.executable, "-B", os.path.join(HERE, "import_sessions.py"), e, o], check=True, capture_output=True)
        with open(o) as f: W = json.load(f)["windows"]
        self.assertTrue(all(w["protections_ok"] and w["profile_verified"] and w["seconds"] == 1800 and w["coverage"] > .99 and 59 < w["unique_valid"] < 62 for w in W))
        r = t.decide(W, "efficiency"); self.assertEqual((r["action"], r["profile"][1], r["needs"]), ("confirm", 300, ["proof yield not yet known well enough"])); self.assertAlmostEqual(r["gain"], 102 / 97 - 1, delta=.02)
        self.assertEqual(t.decide(W, "performance")["action"], "hold")
    def test_missing_is_null(self):
        session(self.d, 5, 5000, 700, clocks=False); os.remove(self.d + "/recoveries"); os.remove(self.d + "/power.csv"); w = m.load(self.d)
        self.assertEqual((w["resets"], w["energy_wh"], w["profile_verified"]), (None, None, None))
    def test_gap_lowers_coverage(self):
        session(self.d, 5, 5000, 700)
        for f in ("graphs", "recoveries", "observations"): cut(self.d, f, lambda L: L[:200] + L[270:])
        w = m.load(self.d); self.assertAlmostEqual(w["coverage"], .9, delta=.01); self.assertAlmostEqual(w["graphs"] / w["seconds"] / w["coverage"], 1.665, delta=.06); self.assertIsNone(w["protections_ok"])
    def test_wrong_clock_is_seen(self): session(self.d, 5, 5000, 700); cut(self.d, "clocks", lambda L: L[:-3] + [L[-3].replace("0x13b", "0x12c")] + L[-2:]); self.assertIs(m.load(self.d)["profile_verified"], False)
    def test_hot_or_slow_fan_fails(self): session(self.d, 5, 5000, 700); cut(self.d, "observations", lambda L: L[:-1] + [L[-1].replace("4500 1 1 1500", "4500 1 1 1850")]); self.assertIs(m.load(self.d)["protections_ok"], False)
    def test_lost_events_are_not_counted(self): session(self.d, 5, 5000, 700); cut(self.d, "tuned-00000005.events", lambda L: L[:-1] + [L[-1][:-1] + "3"]); self.assertIsNone(m.load(self.d)["unique_valid"])
    def test_damage_is_refused(self):
        for i, (f, fn) in enumerate((("tuned-00000005.events", lambda L: L[:-1]), ("graphs", lambda L: L[:-1] + ["77 1"]), ("recoveries", lambda L: L[1:]), ("graphs", lambda L: L[:-1] + ["78" + L[-1][2:]]), ("tuned-00000005.events", lambda L: L[:5] + L[6:]))):
            d = self.d + str(i); session(d, 5, 5000, 700); cut(d, f, fn)
            with self.assertRaises(ValueError, msg=str(i)): m.load(d)
        with self.assertRaises(ValueError): session(self.d, 5, 5000, 700); m.load(self.d, settle_s=600, window_s=1800)
if __name__ == "__main__": unittest.main(warnings="ignore")
