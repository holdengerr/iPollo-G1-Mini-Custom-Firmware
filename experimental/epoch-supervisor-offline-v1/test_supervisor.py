import contextlib
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from epoch_supervisor import Hold, Pins, Receipt, run_one


EXPECTED = "expected app_code=0x12345678 app_data=0x12345678 loader_code=0x12345678 loader_data=0x12345678"
CRC = EXPECTED.replace("expected ", "crc live ", 1)
WANT = EXPECTED.replace("expected ", "crc want ", 1)
VERIFY = "mcu-loader bus=0 stage=verify result=ok"


def status(epoch, pool, next_id, pending, arm):
    return (f"active={epoch} pool={pool} next={next_id} pending={pending} "
            f"records=9 segments=1 arm_observed={arm}\n")


class Fake:
    def __init__(self):
        self.epoch = "1" * 32
        self.pool = 2
        self.next_id = 1003
        self.pending = 0
        self.arm = 4
        self.work = 2
        self.calls = []
        self.safe = True
        self.load_receipt = Receipt(0, True, EXPECTED + "\n" + WANT + "\n" + CRC + "\n", VERIFY + "\n")
        self.host_receipt = Receipt(0, True, "", "")
        self.publish_after_host = True
        self.host_pool_offset = 0
        self.ledger_root = Path("/nonexistent-offline-ledger")

    @contextlib.contextmanager
    def exclusive(self):
        self.calls.append("lock")
        yield

    def quiet_and_safe(self):
        self.calls.append("quiet")
        return self.safe

    def ledger_status(self):
        self.calls.append("status")
        return status(self.epoch, self.pool, self.next_id, self.pending, self.arm)

    def load(self, image):
        self.calls.append("load")
        return self.load_receipt

    def run_host(self, epoch, pool, max_work):
        self.calls.append("host")
        assert max_work == self.work
        if self.publish_after_host:
            self.epoch = epoch
            self.pool = pool + self.host_pool_offset
            self.next_id += self.work
            self.arm = self.work + 1
        return self.host_receipt


class SupervisorTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="epoch-supervisor-fake-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.image = self.root / "image.bin"
        self.host = self.root / "host.lua"
        self.image.write_bytes(b"pinned local fake image")
        self.host.write_bytes(b"pinned local fake host")
        self.pins = Pins(self.image, hashlib.sha256(self.image.read_bytes()).hexdigest(),
                         self.host, hashlib.sha256(self.host.read_bytes()).hexdigest(),
                         EXPECTED, CRC, "1" * 32, 4, 2)
        self.fake = Fake()
        self.intent = self.root / "intents" / ("2" * 32 + ".intent.json")

    def test_success_then_second_epoch(self):
        first = run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertEqual(first["arm_observed"], 3)
        self.assertEqual(self.fake.calls, ["lock", "quiet", "status", "load", "quiet", "host", "status"])
        self.assertEqual(json.loads(self.intent.read_text())["state"], "bounded_epoch_complete")
        next_pins = Pins(self.image, self.pins.image_sha256, self.host, self.pins.host_sha256,
                         EXPECTED, CRC, "2" * 32, 3, 2)
        second = run_one(self.fake, next_pins, self.root / "intents" / ("3" * 32 + ".intent.json"),
                         "3" * 32, 4)
        self.assertEqual(second["next_id"], 1007)
        self.assertEqual(len(list((self.root / "intents").glob("*.intent.json"))), 2)

    def test_prior_pending_blocks_before_load(self):
        self.fake.pending = 1
        with self.assertRaisesRegex(Hold, "prior epoch unresolved"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertNotIn("load", self.fake.calls)
        self.assertFalse(self.intent.exists())

    def test_missing_prior_final_arm_blocks_before_load(self):
        self.fake.arm = 0
        with self.assertRaisesRegex(Hold, "prior epoch unresolved"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertNotIn("load", self.fake.calls)

    def test_incomplete_load_retains_intent_and_blocks_restart(self):
        self.fake.load_receipt = Receipt(1, True, EXPECTED + "\n", "")
        with self.assertRaisesRegex(Hold, "incomplete or ambiguous MCU load"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertNotIn("host", self.fake.calls)
        self.assertEqual(json.loads(self.intent.read_text())["state"], "transition_started")
        with self.assertRaisesRegex(Hold, "prior transition intent"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)

    def test_unknown_delivery_retains_intent(self):
        self.fake.host_receipt = Receipt(1, True, "", "unknown pool delivery")
        with self.assertRaisesRegex(Hold, "delivery unknown"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertEqual(json.loads(self.intent.read_text())["state"], "transition_started")

    def test_duplicate_loader_crc_refuses_host(self):
        self.fake.load_receipt = Receipt(0, True, EXPECTED + "\n" + WANT + "\n" + CRC + "\n" + CRC + "\n", VERIFY + "\n")
        with self.assertRaisesRegex(Hold, "incomplete or ambiguous MCU load"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertNotIn("host", self.fake.calls)

    def test_host_exit_without_terminal_arm_holds(self):
        self.fake.publish_after_host = False
        with self.assertRaisesRegex(Hold, "terminal ARM/ledger settlement"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertEqual(json.loads(self.intent.read_text())["state"], "transition_started")

    def test_terminal_pool_overshoot_holds(self):
        self.fake.host_pool_offset = 1
        with self.assertRaisesRegex(Hold, "ledger root type"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertEqual(json.loads(self.intent.read_text())["state"], "transition_started")

    def test_bare_completed_intent_does_not_authorize_restart(self):
        self.intent.parent.mkdir(mode=0o700)
        self.intent.write_text('{"state":"bounded_epoch_complete"}\n')
        other = self.intent.parent / ("3" * 32 + ".intent.json")
        with self.assertRaisesRegex(Hold, "earlier transition intent not reconciled"):
            run_one(self.fake, self.pins, other, "3" * 32, 3)
        self.assertNotIn("load", self.fake.calls)

    def test_prior_completed_intent_must_match_ledger(self):
        self.intent.parent.mkdir(mode=0o700)
        prior = {"state":"bounded_epoch_complete", "from":"0" * 32,
                 "to":"1" * 32, "pool":2, "next_id":1000, "max_work":3,
                 "final_arm":4, "final_pool":2, "final_next_id":1004,
                 "image_sha256":self.pins.image_sha256, "host_sha256":self.pins.host_sha256}
        (self.intent.parent / ("1" * 32 + ".intent.json")).write_text(json.dumps(prior) + "\n")
        with self.assertRaisesRegex(Hold, "earlier transition intent not reconciled"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertNotIn("load", self.fake.calls)

    def test_incomplete_earlier_intent_blocks_new_path(self):
        self.intent.parent.mkdir(mode=0o700)
        self.intent.write_text('{"state":"transition_started"}\n')
        other = self.intent.parent / ("3" * 32 + ".intent.json")
        with self.assertRaisesRegex(Hold, "earlier transition intent not reconciled"):
            run_one(self.fake, self.pins, other, "3" * 32, 3)
        self.assertNotIn("load", self.fake.calls)

    def test_wrong_pin_blocks_before_lock(self):
        self.image.write_bytes(b"changed")
        with self.assertRaisesRegex(Hold, "candidate identity mismatch"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 3)
        self.assertEqual(self.fake.calls, [])

    def test_bounded_work_cap(self):
        within = Pins(self.image, self.pins.image_sha256, self.host, self.pins.host_sha256,
                      EXPECTED, CRC, "1" * 32, 4, 1024)
        within.validate()
        excessive = Pins(self.image, self.pins.image_sha256, self.host, self.pins.host_sha256,
                         EXPECTED, CRC, "1" * 32, 4, 1025)
        with self.assertRaisesRegex(Hold, "invalid identity or work cap"):
            excessive.validate()

    def test_pool_generation_discontinuity_blocks(self):
        with self.assertRaisesRegex(Hold, "pool generation discontinuity"):
            run_one(self.fake, self.pins, self.intent, "2" * 32, 5)
        self.assertNotIn("load", self.fake.calls)


if __name__ == "__main__":
    unittest.main()
