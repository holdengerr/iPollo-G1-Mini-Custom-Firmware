import json, os, unittest
import tuner as t
BASE = dict(zip(t.KEYS, t.BASELINE)); LOW = dict(BASE, second=300)
def win(profile, gps=1.665, watts=102.0, uniq=0.86, hours=2.0, block=None, resets=1.5, ok=True, energy=True, **k):
    T = 3600 * hours; w = dict(name="w", profile=profile, seconds=T, coverage=1.0, graphs=gps * T, resets=resets * T / 60, unique_valid=round(gps * T / 42 * uniq),
             accepted_difficulty=round(gps * T / 42 * uniq * .98), energy_wh=watts * hours if energy else None, energy_seconds=T if energy else None, block=block, protections_ok=ok, profile_verified=ok)
    w.update(k); return w
def pair(n=2, hours=2.0, cand=None, base=None):          # A B, B A, A B ...
    return [win(BASE, hours=hours, block=i, start=2 * i + i % 2, **(base or {})) for i in range(n)] + [win(LOW, hours=hours, block=i, start=2 * i + 1 - i % 2, **(cand or {})) for i in range(n)]
class T(unittest.TestCase):
    def act(self, w, o="performance", **k): return t.decide(w, o, **k)["action"]
    def test_display_factor_used_once(self):
        self.assertAlmostEqual(t.raw_rate_from_display(1.666 * .85), 1.666)
        m = t.measures([win(BASE)]); self.assertAlmostEqual(m["effective_gps"][0] / m["raw_gps"][0], m["yield"][0], 6)
    def test_equal_profiles_hold(self): self.assertEqual(self.act(pair(cand=dict(gps=1.667))), "hold")
    def test_gain_needs_yield_then_promotes(self):
        self.assertEqual(self.act(pair(cand=dict(gps=1.75))), "confirm")
        self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.75))), "promote")
    def test_missing_evidence_or_blocks_only_confirms(self):
        self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.75, ok=False))), "confirm")
        w = pair(hours=60, cand=dict(gps=1.75))
        for x in w: x["block"] = None
        self.assertEqual(self.act(w), "confirm")
    def test_lost_proofs_veto(self): self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.75, uniq=.70))), "hold")
    def test_lucky_shares_do_not_win(self): self.assertEqual(self.act(pair(cand=dict(uniq=1.2))), "hold")
    def test_limits_and_resets_block(self):
        for k, v in dict(ddr_mhz=2112, vddr_mv=1500, vcore_mv=1080, second=330).items():
            w = pair(hours=60, cand=dict(gps=1.8))
            for x in w[2:]: x["profile"] = dict(BASE, **{k: v})
            self.assertEqual(self.act(w), "hold", k)
        self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.8, resets=5))), "hold")
        self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.8, max_sensor_code=1951))), "hold")
        w = pair(hours=60, cand=dict(gps=1.8)); w[2]["resets"] = w[3]["resets"] = None; self.assertEqual(self.act(w), "hold")
    def test_efficiency(self):
        c = dict(gps=1.64, watts=90.0)
        self.assertEqual(self.act(pair(hours=60, cand=c)), "hold")
        for o in ("efficiency", "balanced", "low_power"): self.assertEqual(self.act(pair(hours=60, cand=c), o), "promote", o)
        self.assertEqual(self.act(pair(hours=60, cand=dict(c, energy=False)), "efficiency"), "hold")
        self.assertEqual(self.act(pair(hours=60, cand=dict(gps=1.4, watts=70)), "low_power"), "hold")
    def test_budget(self):
        r = t.decide(pair(hours=60, cand=dict(gps=1.6, watts=90)), "power_budget", budget=95); self.assertEqual((r["action"], r["profile"][1]), ("promote", 300))
        r = t.decide(pair(hours=60, cand=dict(gps=1.6, watts=98)), "power_budget", budget=95); self.assertIsNone(r["profile"])
        r = t.decide(pair(hours=60, cand=dict(gps=1.6, watts=90)), "power_budget", budget=110); self.assertEqual(r["action"], "hold")
        with self.assertRaises(ValueError): t.decide(pair(), "power_budget")
    def test_bad_data_refused(self):
        for k, v in dict(seconds=0, coverage=1.2, graphs=1e9, energy_wh=0, resets=float("nan")).items():
            w = pair(); w[0][k] = v
            with self.assertRaises(ValueError, msg=k): t.decide(w, "performance")
    def test_archive_never_promotes(self):
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "operating_points.json"), encoding="utf-8") as f: W = json.load(f)["windows"]
        for o in t.OBJECTIVES: self.assertEqual(self.act(W, o, budget=95 if o == "power_budget" else None), "hold")
    def test_order_must_be_balanced(self):
        w = pair(hours=60, cand=dict(gps=1.75)); w[1]["start"], w[3]["start"] = 2, 3
        r = t.decide(w, "performance"); self.assertEqual((r["action"], r["needs"]), ("confirm", ["test order not shown to be balanced"]))
    def test_steady_drift_cancels(self):
        for flip, act in ((True, "hold"), (False, "confirm")):
            W = []
            for i, p in enumerate((BASE, LOW, LOW, BASE) if flip else (BASE, LOW, BASE, LOW)): W.append(win(p, gps=1.6 * (1 + .012 * i), hours=8, block=i // 2, start=i))
            self.assertEqual(self.act(W), act)
    def test_blocks_that_disagree_do_not_win(self):
        w = pair(hours=4, cand=dict(gps=1.70)); self.assertNotEqual(self.act(w), "hold"); w[2]["graphs"] *= 1.03; w[3]["graphs"] *= .97; self.assertEqual(self.act(w), "hold")
    def test_planned_looks(self):
        for k, c in ((1, 1.645), (2, 1.678), (3, 1.710), (4, 1.733)): self.assertAlmostEqual(t.obf(k), c, 2)      # published table values
        w = pair(hours=.25, cand=dict(gps=1.70)); self.assertNotEqual(self.act(w), "hold"); r = t.decide(w, "performance", look=1, looks=4)
        self.assertEqual((r["action"], r["next"]), ("hold", "run the next planned group"))
        self.assertEqual(t.decide(pair(hours=4), "performance", look=1, looks=4)["next"], "stop")
        with self.assertRaises(ValueError): t.decide(w, "performance", look=3, looks=2)
    def test_reset_count_sets_the_error(self): self.assertGreater(t.graph_error(1000, 30, 600), 1.3 * t.graph_error(1000, 15, 600))
    def test_plan(self):
        self.assertAlmostEqual(t.seconds_needed(.05, "shares") / 3600, 40.6, 0); self.assertLess(t.seconds_needed(.01), 6000)
if __name__ == "__main__": unittest.main()
