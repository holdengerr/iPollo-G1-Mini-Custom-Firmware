import unittest

from stock_mimic_policy import Job, StockMimicHost, frame_for


def job(job_id: int, height: int = 123, prepow_byte: int | None = None) -> Job:
    return Job(job_id, height, bytes([prepow_byte if prepow_byte is not None else job_id]) * 238, 1)


class StockMimicReplay(unittest.TestCase):
    def host(self) -> StockMimicHost:
        seeds = iter(bytes([i]) * 8 for i in range(1, 6))
        return StockMimicHost(lambda: next(seeds), max_work=4)

    def test_changed_job_replaces_without_prior_proof(self):
        h = self.host()
        a = h.job(job(17), 0)
        b = h.job(job(18), 4000)
        self.assertEqual([w.generation for w in h.tracked], [1, 2])
        self.assertNotEqual(a.sha256, b.sha256)
        self.assertEqual(a.seed[2], 0x21)
        self.assertEqual(a.seed[3], 0)
        self.assertEqual(len(a.frame), 260)
        self.assertEqual(a.frame, frame_for(a.job, a.seed))
        self.assertEqual(h.current, b)
        self.assertEqual(h.state, "RUNNING")

    def test_late_old_result_unique_exact_work_and_grace(self):
        h = self.host()
        a = h.job(job(17), 0)
        h.job(job(18), 4000)
        chosen = h.result(b"old-result", 5000,
                          lambda frame, result: frame[4:242] == a.job.prepow)
        self.assertEqual(chosen, a)
        self.assertEqual(h.events[-1]["job_id"], 17)

    def test_no_proof_refresh_same_prepow_is_ambiguous(self):
        h = self.host()
        a = h.job(job(17), 0)
        self.assertIsNone(h.no_proof_deadline(9000))
        b = h.no_proof_deadline(10000)
        self.assertNotEqual(a.seed, b.seed)
        self.assertEqual(a.job.prepow, b.job.prepow)
        self.assertIsNone(h.result(b"cycle", 11000,
                                   lambda frame, result: frame[4:242] == a.job.prepow))
        self.assertEqual(h.events[-1]["reason"], "ambiguous_generation")

    def test_stale_height_and_pool_generation_quarantine(self):
        h = self.host()
        a = h.job(job(17), 0)
        h.job(job(18, height=124), 4000)
        self.assertIsNone(h.result(b"late", 5000,
                                   lambda frame, result: frame[4:242] == a.job.prepow))
        self.assertEqual(h.events[-1]["reason"], "height_changed")
        h2 = self.host()
        a2 = h2.job(job(17), 0)
        h2.job(Job(18, 123, bytes([18]) * 238, 1, pool_generation=2), 4000)
        self.assertIsNone(h2.result(b"late", 5000,
                                    lambda frame, result: frame[4:242] == a2.job.prepow))
        self.assertEqual(h2.events[-1]["reason"], "pool_generation_changed")

    def test_same_height_old_result_after_grace_quarantined(self):
        h = self.host()
        a = h.job(job(17), 0)
        h.job(job(18), 4000)
        self.assertIsNone(h.result(b"late", 31000,
                                   lambda frame, result: frame[4:242] == a.job.prepow))
        self.assertEqual(h.events[-1]["reason"], "same_height_grace_expired")

    def test_faults_and_budget_stop_or_hold(self):
        for category in ("G1_IO", "G1_RECOVERY", "THERMAL", "UART_OWNER_LOST", "POOL_DISCONNECT"):
            with self.subTest(category=category):
                h = self.host()
                h.job(job(17), 0)
                h.fault(category)
                self.assertIsNone(h.job(job(18), 1000))
                self.assertEqual(len(h.tracked), 1)
        h = self.host()
        for i in range(4):
            h.job(job(17 + i), i * 1000)
        self.assertIsNone(h.job(job(22), 5000))
        self.assertEqual(len(h.tracked), 4)


if __name__ == "__main__":
    unittest.main(verbosity=2)
