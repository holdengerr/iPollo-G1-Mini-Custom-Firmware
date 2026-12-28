"""Focused fixtures for the whole-window pool-response score."""

import unittest

from score_submissions import score


META = {"start_monotonic_ns": 0, "end_monotonic_ns": 10_000_000_000}


def submit(submit_id, when):
    return {"event": "pool_submit", "submit_id": submit_id,
            "submit_monotonic_ns": when}


def response(submit_id, when, decision=True, difficulty=1):
    return {"event": "pool_response", "submit_id": submit_id,
            "response_monotonic_ns": when, "pool_accepted": decision,
            "difficulty": difficulty, "generation_id": "g1"}


class SubmissionScoreTests(unittest.TestCase):
    def test_valid_mixed_difficulty_and_rejections(self):
        events = [response("a", 1_000_000_000, difficulty=1),
                  response("b", 2_000_000_000, difficulty=4),
                  {**response("c", 3_000_000_000, decision=False),
                   "rejection_text": "stale share"},
                  {**response("d", 4_000_000_000, decision=False),
                   "rejection_text": "duplicate share"}]
        result = score(META, events)
        self.assertEqual(result["accepted_difficulty_sum"], "5")
        self.assertEqual(result["accepted_work_per_second"], 0.5)
        self.assertEqual((result["accepted"], result["rejected"],
                          result["stale_rejections"], result["duplicate_rejections"]),
                         (2, 2, 1, 1))
        self.assertIsNone(result["accepted_work_per_kwh"])

    def test_missing_or_non_boolean_decision_is_invalid(self):
        for value in (None, "true", "false", 1, 0):
            with self.subTest(value=value):
                event = response("x", 1_000_000_000)
                if value is None:
                    del event["pool_accepted"]
                else:
                    event["pool_accepted"] = value
                with self.assertRaisesRegex(ValueError, "pool_accepted must be a Boolean"):
                    score(META, [event])

    def test_late_and_unanswered_submissions_do_not_enter_window_score(self):
        events = [submit("answered", 1_000_000_000),
                  submit("late", 2_000_000_000),
                  submit("unanswered", 3_000_000_000),
                  response("answered", 4_000_000_000, difficulty=2),
                  response("late", 11_000_000_000, difficulty=3)]
        result = score(META, events)
        self.assertEqual(result["accepted"], 1)
        self.assertEqual(result["accepted_difficulty_sum"], "2")
        self.assertEqual(result["accepted_work_per_second"], 0.2)
        self.assertEqual(result["submit_events_in_window"], 3)
        self.assertEqual(result["pending_submissions_at_end"], 2)
        self.assertEqual(result["late_responses_for_window_submissions"], 1)
        self.assertEqual(result["unresolved_submissions_in_capture"], 1)

    def test_out_of_window_malformed_response_is_still_invalid(self):
        event = response("late", 11_000_000_000)
        event["pool_accepted"] = "yes"
        with self.assertRaisesRegex(ValueError, "pool_accepted must be a Boolean"):
            score(META, [submit("late", 1_000_000_000), event])

    def test_response_only_legacy_capture_preserves_primary_score(self):
        result = score(META, (event for event in [response("x", 1_000_000_000, difficulty=7)]))
        self.assertEqual(result["accepted_difficulty_sum"], "7")
        self.assertEqual(result["accepted_work_per_second"], 0.7)
        self.assertEqual(result["submit_events_in_window"], 0)
        self.assertEqual(result["pending_submissions_at_end"], 0)

    def test_duplicate_submit_or_both_in_window_and_late_response_invalid(self):
        with self.assertRaisesRegex(ValueError, "duplicate pool submit_id"):
            score(META, [submit("x", 1), submit("x", 2)])
        with self.assertRaisesRegex(ValueError, "both inside and after"):
            score(META, [submit("x", 1), response("x", 2), response("x", 11_000_000_000)])


if __name__ == "__main__":
    unittest.main()
