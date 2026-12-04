from copy import deepcopy
from pathlib import Path
import unittest

from score_custom_run_v1 import read_events, score


HERE = Path(__file__).resolve().parent
FIXTURE = HERE / "fixtures/custom_run_sanitized.jsonl"


class ScorerTests(unittest.TestCase):
    def setUp(self):
        self.rows = read_events(FIXTURE)

    def test_sanitized_receipt_shape(self):
        got = score(self.rows)
        self.assertEqual((got["accepted"], got["rejected"], got["accepted_difficulty"]), (1, 0, "1"))
        self.assertEqual(got["run_seconds"], "180.06")
        self.assertEqual(got["response_latency_ms_median"], "230")
        self.assertIsNone(got["accepted_difficulty_per_kwh"])

    def test_rejection_and_recovery(self):
        rows = deepcopy(self.rows)
        response = next(r for r in rows if r.get("event") == "pool_response")
        response["pool_accepted"] = False
        response["pool_error"] = "stale duplicate"
        end = next(r["monotonic_ns"] for r in rows if r.get("event") == "run_end")
        got = score(rows, {"recovery_start_monotonic_ns": end+1_000_000_000,
                           "recovery_end_monotonic_ns": end+11_000_000_000})
        self.assertEqual((got["accepted"], got["rejected"], got["stale_rejections"],
                          got["duplicate_rejections"]), (0, 1, 1, 1))
        self.assertEqual(got["recovery_seconds"], "10")
        self.assertEqual(got["accepted_difficulty"], "0")

    def test_mismatched_attribution_rejected(self):
        rows = deepcopy(self.rows)
        next(r for r in rows if r.get("event") == "pool_response")["cmd00_sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "mismatches submit"):
            score(rows)

    def test_late_response_not_credited(self):
        rows = deepcopy(self.rows)
        end = next(r["monotonic_ns"] for r in rows if r.get("event") == "run_end")
        next(r for r in rows if r.get("event") == "pool_response")["response_monotonic_ns"] = end + 1
        got = score(rows)
        self.assertEqual(got["accepted"], 0)
        self.assertEqual(got["late_response_ids"], ["example-1"])


if __name__ == "__main__":
    unittest.main()
