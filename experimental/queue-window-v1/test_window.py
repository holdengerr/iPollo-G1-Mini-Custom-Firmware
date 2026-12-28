import unittest
from dataclasses import replace
from window import FIELDS, Snapshot, compare, MAX


def snap(tick, **values):
    counts = dict.fromkeys(FIELDS, 0)
    counts.update(launch=1, job=1)
    counts.update(values)
    counts.update(extracted=counts["enqueued"], admitted=counts["retired"])
    counts["ready"] = counts["enqueued"] + counts["blocked"]
    counts["polls"] = counts["ready"] + tick * 16384
    through = sum(counts[k] for k in FIELDS[:12]) + counts["full_copy"]
    return Snapshot(7, tick * 16384, through, tuple(counts.values()))


class TestWindow(unittest.TestCase):
    def test_carry(self):
        a = snap(1, enqueued=3, first=2, depth=3, peak=3)
        b = snap(3, enqueued=5, first=4, retired=3, cleared_unsent=1, depth=1, peak=4,
                 launch=2, job=2, lost_events=3, lost_snapshots=1)
        r = compare(a, b)
        self.assertEqual(r["new_cleared_unsent"], [0, 1])
        self.assertEqual(r["new_retired"], [0, 2])
        self.assertEqual(r["new_first"], [1, 2])
        self.assertIsNone(r["capture_job"])
        self.assertEqual(r["counts"]["lost_events"], 3)

    def test_old_ack(self):
        a = snap(1, enqueued=1, first=1, peak=1, depth=1)
        b = snap(2, enqueued=2, first=1, retired=1, peak=1, depth=1)
        self.assertEqual(compare(a, b)["new_retired"], [0, 0])
        self.assertEqual(compare(a, b)["new_unsent"], 1)

    def test_full(self):
        # A clean replacement can inspect the latch before a partial status
        # and again after. The counter boundary can split these two copies.
        a = snap(1, enqueued=4, first=4, peak=4, depth=4)
        b = snap(2, enqueued=4, first=4, peak=4, depth=4, blocked=100, full_copy=1)
        c = snap(3, enqueued=4, first=4, peak=4, cleared_sent=4, blocked=101, full_copy=2,
                 launch=2, job=2)
        self.assertEqual(compare(a, b)["counts"]["extracted"], 0)
        self.assertEqual(compare(a, b)["capture_job"], 1)
        self.assertEqual(compare(a, c)["counts"]["full_copy"], 2)
        self.assertEqual(compare(b, c)["counts"]["cleared_sent"], 4)

    def test_poll_boundaries(self):
        a = snap(1)
        b = snap(2)
        def adjust(delta):
            words = list(b.words)
            words[FIELDS.index("polls")] = a.words[FIELDS.index("polls")] + delta
            return replace(b, words=tuple(words))
        for polls in (16384, 32768):
            self.assertEqual(compare(a, adjust(polls))["counts"]["polls"], polls)
        for polls in (16383, 32769):
            with self.assertRaises(ValueError):
                compare(a, adjust(polls))

    def test_negative(self):
        a = snap(1)
        b = snap(2)
        bad = [a, replace(b, session=8), replace(b, turn=17000), replace(b, through=5),
               snap(2, job=2), snap(2, launch=2), snap(2, peak=1), snap(2, retry=1),
               snap(2, defers=MAX), snap(2, enqueued=1), snap(2, retired=1),
               snap(2, expired=1), snap(2, full_copy=1), snap(2, blocked=1), snap(2, depth=1)]
        for s in bad:
            with self.subTest(s=s), self.assertRaises(ValueError):
                compare(a, s)

    def test_carry_bounds(self):
        # Exhaust every split of the initial queue into already transmitted
        # and unsent slots. Force a clean change, then capture one new batch.
        for depth in range(5):
            for initial in range(depth + 1):
                a = snap(1, enqueued=depth, first=initial, peak=depth, depth=depth)
                for late in range(depth - initial + 1):
                    for retired in range(initial + late + 1):
                        for new in range(5):
                            for sent in range(new + 1):
                                b = snap(2, enqueued=depth + new, first=initial + late + sent,
                                         peak=max(depth, new), depth=new - sent,
                                         retired=retired + sent, job=2, launch=2,
                                         cleared_sent=initial + late - retired,
                                         cleared_unsent=depth - initial - late)
                                r = compare(a, b)
                                for k, answer in (("new_retired", sent), ("new_first", sent),
                                                  ("new_cleared_unsent", 0),
                                                  ("new_outstanding", new - sent)):
                                    lo, hi = r[k]
                                    self.assertLessEqual(lo, answer)
                                    self.assertGreaterEqual(hi, answer)


if __name__ == "__main__":
    unittest.main()
