import json
import os
import tempfile
import unittest
from pathlib import Path

from score_archives import extract, poisson_count_interval

WORKSPACE = Path(os.environ.get("G1_RESEARCH_WORKSPACE", Path(__file__).resolve().parents[3].parent))
ROOT = WORKSPACE / "outputs/custom-pipeline-overnight/hardware/runs"
RUNS = (
    ROOT / "async-timer3-v7-rescue-lane1-600s-20261204-105607z/SUSTAINED_METRICS.json",
    ROOT / "async-timer3-v7-lateproof-lane1-600s-20261204-113153z/SUSTAINED_METRICS.json",
    ROOT / "hour-v3-lane1-20261204-134455z/analysis/HOUR_AUDIT.json",
)
STOCK = WORKSPACE / "outputs/host-scheduling-experiment"


@unittest.skipUnless(RUNS[2].exists() and STOCK.exists(),
                     "saved physical archives are outside this source checkout")
class ScoreArchiveTests(unittest.TestCase):
    def test_saved_archives(self):
        rows = [extract(path) for path in RUNS]
        self.assertEqual([r["accepted_count"] for r in rows], [7, 10, 37])
        self.assertEqual([r["accepted_difficulty"] for r in rows], ["7", "10", "37"])
        self.assertEqual([r["exact_proofs"] for r in rows], [14, 13, 57])
        self.assertEqual([r["quarantined_valid_proofs"] for r in rows], [7, 3, 20])
        self.assertAlmostEqual(float(rows[2]["difficulty_per_host_hour"]), 36.999075, places=5)
        self.assertTrue(all(r["measured_wall_efficiency"] is None for r in rows))

    def test_count_interval(self):
        self.assertAlmostEqual(poisson_count_interval(0)[1], -__import__("math").log(.025), places=7)
        for count in (7, 10, 37):
            low, high = poisson_count_interval(count)
            self.assertLess(low, count)
            self.assertGreater(high, count)

    def test_mixed_difficulty_suppresses_count_interval(self):
        value = json.loads(RUNS[0].read_text())
        value["accepted_share_receipts"][0]["difficulty"] = "2"
        value["accepted_difficulty_total"] = "8"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "metrics.json"
            path.write_text(json.dumps(value))
            row = extract(path)
        self.assertEqual(row["accepted_difficulty"], "8")
        self.assertIsNone(row["count_poisson_95_per_hour"])

    def test_rejects_inconsistent_receipts(self):
        value = json.loads(RUNS[0].read_text())
        value["accepted_difficulty_total"] = "8"
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "metrics.json"
            path.write_text(json.dumps(value))
            with self.assertRaises(ValueError):
                extract(path)

    def test_stock_measurement_counter_only(self):
        paths = [STOCK / f"sched-baseline-{stamp}.csv" for stamp in
                 (1783380122, 1783383212)]
        rows = [extract(path) for path in paths]
        self.assertEqual([r["accepted_count"] for r in rows], [41, 30])
        self.assertEqual([r["displayed_clock_pairs"] for r in rows],
                         [[['175', '315']], [['175', '315']]])
        self.assertTrue(all(r["accepted_difficulty"] is None for r in rows))
        self.assertAlmostEqual(float(rows[0]["raw_accepted_per_minute"]), 2.0538, places=3)

    def test_stock_counter_drop_rejected(self):
        content = (STOCK / "sched-baseline-1783380122.csv").read_text()
        lines = content.splitlines()
        first_measure = next(i for i, line in enumerate(lines) if ',measure,' in line)
        cells = lines[first_measure + 1].split(',')
        cells[8] = '-1'
        lines[first_measure + 1] = ','.join(cells)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "stock.csv"
            path.write_text('\n'.join(lines))
            with self.assertRaises(ValueError):
                extract(path)


if __name__ == "__main__":
    unittest.main()
