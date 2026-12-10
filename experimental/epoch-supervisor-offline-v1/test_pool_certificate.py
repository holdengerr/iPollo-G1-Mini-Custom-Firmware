"""Local synthetic journal format tests; no native helper or target adapter."""
import contextlib
import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from epoch_supervisor import Hold, LedgerStatus, Pins, Receipt, _certify_terminal_pool, run_one
from test_supervisor import CRC, EXPECTED, WANT, VERIFY

E0, E1, E2, E3 = (str(i) * 32 for i in range(4))
IMAGE_PIN = "a" * 64
BOOT_PIN = "b" * 64


def write_chain(root: Path, bodies: list[str]) -> None:
    raw = bytearray()
    for body in bodies:
        data = body.encode("ascii")
        raw.extend(len(data).to_bytes(4, "big"))
        raw.extend(hashlib.sha256(data).hexdigest().encode("ascii"))
        raw.extend(data)
    segment = bytes(raw)
    (root / "segment.000000").write_bytes(segment)
    (root / "root.lock").touch(exist_ok=True)
    digest = hashlib.sha256(segment).hexdigest()
    chain = hashlib.sha256(f"000000|{'0' * 64}|{digest}".encode("ascii")).hexdigest()
    (root / "HEAD").write_text(f"G22SEG1|0|{chain}\n", encoding="ascii")


class LocalAdapter:
    def __init__(self, root: Path):
        self.ledger_root = root
        self.bodies = [f"E|{E0}|{IMAGE_PIN}|{BOOT_PIN}|1",
                       f"E|{E1}|{IMAGE_PIN}|{BOOT_PIN}|2",
                       f"O|{E1}|4|4dc10004|1000|2"]
        self.calls = []
        self.advances = 0
        self.status_pool_override = None
        self.refresh()

    def refresh(self):
        write_chain(self.ledger_root, self.bodies)

    @contextlib.contextmanager
    def exclusive(self):
        self.calls.append("exclusive")
        yield

    def quiet_and_safe(self):
        self.calls.append("quiet")
        return True

    def load(self, image):
        self.calls.append("load")
        return Receipt(0, True, EXPECTED + "\n" + WANT + "\n" + CRC + "\n", VERIFY + "\n")

    def ledger_status(self):
        self.calls.append("status")
        active = E0
        pool = 0
        arm = 0
        for body in self.bodies:
            parts = body.split("|")
            if parts[0] == "E":
                active, pool, arm = parts[1], int(parts[4]), 0
            elif parts[0] == "P":
                pool = int(parts[2])
            elif parts[0] == "O":
                arm = int(parts[2])
        if self.status_pool_override is not None and "host" in self.calls:
            pool = self.status_pool_override
        return (f"active={active} pool={pool} next=1000 pending=0 "
                f"records={len(self.bodies)} segments=1 arm_observed={arm}\n")

    def run_host(self, epoch, pool, max_work):
        self.calls.append("host")
        self.bodies.append(f"E|{epoch}|{IMAGE_PIN}|{BOOT_PIN}|{pool}")
        for generation in range(pool + 1, pool + self.advances + 1):
            self.bodies.append(f"P|{epoch}|{generation}")
        terminal = pool + self.advances
        self.bodies.append(f"O|{epoch}|{max_work + 1}|{0x4dc10000 + max_work + 1:08x}|1000|{terminal}")
        self.refresh()
        return Receipt(0, True, "", "")


class SyntheticCertificateTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="g22-epoch-public-")
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        root = self.base / "journal"
        root.mkdir(mode=0o700)
        self.adapter = LocalAdapter(root)
        self.image, self.host = self.base / "image.bin", self.base / "host.lua"
        self.image.write_bytes(b"synthetic MCU")
        self.host.write_bytes(b"synthetic host")
        self.pins = Pins(self.image, hashlib.sha256(self.image.read_bytes()).hexdigest(),
                         self.host, hashlib.sha256(self.host.read_bytes()).hexdigest(),
                         EXPECTED, CRC, E1, 4, 2)
        self.intents = self.base / "intents"

    def transition(self):
        return run_one(self.adapter, self.pins, self.intents / (E2 + ".intent.json"), E2, 3)

    def test_fixture_is_byte_deterministic(self):
        first_segment = (self.adapter.ledger_root / "segment.000000").read_bytes()
        first_head = (self.adapter.ledger_root / "HEAD").read_bytes()
        other = self.base / "second-journal"
        other.mkdir(mode=0o700)
        write_chain(other, self.adapter.bodies)
        self.assertEqual((other / "segment.000000").read_bytes(), first_segment)
        self.assertEqual((other / "HEAD").read_bytes(), first_head)

    def test_reconnect_and_subsequent_epoch(self):
        self.adapter.advances = 1
        first = self.transition()
        self.assertEqual(first["durable_pool_advances"], (4,))
        following = Pins(self.image, self.pins.image_sha256, self.host, self.pins.host_sha256,
                         EXPECTED, CRC, E2, 3, 2)
        self.adapter.advances = 0
        second = run_one(self.adapter, following, self.intents / (E3 + ".intent.json"), E3, 5)
        self.assertEqual(second["pool"], 5)

    def test_sixteen_allowed_seventeen_rejected(self):
        self.adapter.advances = 16
        self.assertEqual(len(self.transition()["durable_pool_advances"]), 16)
        # A separate fixture is needed because completed intents are immutable.
        with tempfile.TemporaryDirectory(prefix="g22-epoch-17-") as td:
            root = Path(td) / "journal"
            root.mkdir(mode=0o700)
            adapter = LocalAdapter(root)
            adapter.advances = 17
            with self.assertRaisesRegex(Hold, "host reconnect budget exceeded"):
                run_one(adapter, self.pins, Path(td) / "intents" / (E2 + ".intent.json"), E2, 3)

    def test_unsourced_overshoot_and_jump_rejected(self):
        self.adapter.status_pool_override = 4
        with self.assertRaisesRegex(Hold, "terminal pool lacks durable reconnect certificate"):
            self.transition()
        with tempfile.TemporaryDirectory(prefix="g22-epoch-jump-") as td:
            root = Path(td) / "journal"
            root.mkdir(mode=0o700)
            adapter = LocalAdapter(root)
            adapter.bodies += [f"E|{E2}|{IMAGE_PIN}|{BOOT_PIN}|3",
                               f"P|{E2}|5", f"O|{E2}|3|4dc10003|1000|5"]
            adapter.refresh()
            after = LedgerStatus.parse(adapter.ledger_status())
            with self.assertRaisesRegex(Hold, "unsourced or nonsequential pool advance"):
                _certify_terminal_pool(root, after, 3, 2)

    def test_rehashed_malformed_record_is_hold(self):
        self.adapter.bodies += [f"E|{E2}|{IMAGE_PIN}|{BOOT_PIN}|3",
                               f"P|{E2}|x", f"O|{E2}|3|4dc10003|1000|4"]
        self.adapter.refresh()
        after = LedgerStatus(E2, 4, 1000, 0, 6, 1, 3)
        with self.assertRaisesRegex(Hold, "malformed durable pool certificate field"):
            _certify_terminal_pool(self.adapter.ledger_root, after, 3, 2)

    def test_wrong_hash_chain_is_hold(self):
        self.adapter.advances = 1
        self.transition()
        head = self.adapter.ledger_root / "HEAD"
        head.write_text(f"G22SEG1|0|{'f' * 64}\n", encoding="ascii")
        after = LedgerStatus(E2, 4, 1000, 0, 6, 1, 3)
        with self.assertRaisesRegex(Hold, "HEAD mismatch"):
            _certify_terminal_pool(self.adapter.ledger_root, after, 3, 2)


if __name__ == "__main__":
    unittest.main()
