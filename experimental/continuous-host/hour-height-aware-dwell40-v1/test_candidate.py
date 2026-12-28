"""Checkout-local source-diff gate and synthetic pool-timeline replay.

The event replay is a policy model. The real Lua path was separately exercised
under QEMU/PTy/fake pool; see README.md. No live receipts are read here.
"""
from __future__ import annotations

import sys
import unittest
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
sys.path.insert(0, str(REPO / "tools/measurement"))
from hour_v3_audit import audit  # noqa: E402

BASE = HERE / "base_hour_v3.lua"
CANDIDATE = HERE / "custom_mcu_host_async_height_dwell40_v1.lua"
BASE_SHA256 = "b9ed7d5d70c0ba2653e841cc0382ecd8cda1c2ce8e16825fffc96df883f0ecf8"


def replaced_once(source: str, before: str, after: str) -> str:
    assert source.count(before) == 1, f"expected one source match: {before[:45]}"
    return source.replace(before, after, 1)


def expected_candidate() -> str:
    source = BASE.read_text()
    source = replaced_once(
        source,
        '  local min_dwell_ns=tonumber(os.getenv("G1_MIN_NO_PROOF_DWELL_SECONDS") or "20")*1000000000\n',
        '  local min_dwell_ns=tonumber(os.getenv("G1_MIN_NO_PROOF_DWELL_SECONDS") or "20")*1000000000\n'
        '  local same_height_dwell_ns=40000000000\n',
    )
    source = replaced_once(
        source,
        '  assert(min_dwell_ns>=0 and min_dwell_ns<=60000000000)\n',
        '  assert(min_dwell_ns>=0 and min_dwell_ns<=60000000000)\n'
        '  assert(min_dwell_ns==20000000000,"height-changing dwell must be exactly 20 seconds")\n'
        '  emit({event="effective_dwell_policy",monotonic_ns=mono(),\n'
        '        same_height_changed_job_seconds=same_height_dwell_ns/1000000000,\n'
        '        height_changed_job_seconds=min_dwell_ns/1000000000,\n'
        '        no_proof_refresh_seconds=refresh_ns/1000000000,\n'
        '        same_height_grace_seconds=grace_ns/1000000000})\n',
    )
    source = replaced_once(
        source,
        '        elseif current.job_key~=job_key(latest) and now-current.sent_ns>=min_dwell_ns then\n'
        '          dispatch(latest,"changed_job")\n'
        '        elseif now-current.sent_ns>=refresh_ns then dispatch(latest,"no_proof_refresh") end\n',
        '        elseif current.job_key~=job_key(latest) then\n'
        '          if now-current.sent_ns>=\n'
        '              (current.job.height==latest.height and same_height_dwell_ns or min_dwell_ns) then\n'
        '            dispatch(latest,"changed_job")\n'
        '          end\n'
        '        elseif now-current.sent_ns>=refresh_ns then dispatch(latest,"no_proof_refresh") end\n',
    )
    return source


def decision(current_key: str, current_height: int, latest_key: str,
             latest_height: int, elapsed_s: float, refresh_s: int = 60) -> str | None:
    """Mirror only the changed-job/refresh branch for deterministic timelines."""
    if current_key != latest_key:
        dwell = 40 if current_height == latest_height else 20
        return "changed_job" if elapsed_s >= dwell else None
    return "no_proof_refresh" if elapsed_s >= refresh_s else None


class CandidateTests(unittest.TestCase):
    def test_exact_source_delta_and_pin(self):
        self.assertEqual(sha256(BASE.read_bytes()).hexdigest(), BASE_SHA256)
        self.assertEqual(CANDIDATE.read_text(), expected_candidate())

    def test_same_height_timeline_and_refresh_bypass(self):
        # Synthetic pool sends job B at t=1 while job A remains unresolved.
        for t in (1, 12, 20, 39.99):
            self.assertIsNone(decision("A", 100, "B", 100, t, refresh_s=12))
        self.assertEqual(decision("A", 100, "B", 100, 40, refresh_s=12), "changed_job")

    def test_height_change_retains_twenty_seconds(self):
        self.assertIsNone(decision("A", 100, "B", 101, 19.99))
        self.assertEqual(decision("A", 100, "B", 101, 20), "changed_job")

    def test_unchanged_job_retains_refresh(self):
        self.assertIsNone(decision("A", 100, "A", 100, 59.99))
        self.assertEqual(decision("A", 100, "A", 100, 60), "no_proof_refresh")

    def test_synthetic_exact_work_attribution(self):
        good = REPO / "tools/measurement/fixtures/hour_v3_compact/compact"
        result = audit(good / "receipts", good / "EVENTS.jsonl")
        self.assertEqual(result["work_count"], 2)
        self.assertEqual(result["proof_count"], result["ack_count"])
        self.assertEqual(result["proofs"][0]["independent_matches"], [2])
        self.assertEqual(result["pool_accepted"], 1)


if __name__ == "__main__":
    unittest.main()
