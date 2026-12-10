"""Focused native/ARM tests for the chained O observation record."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
from build import compile_ledger

HERE = Path(__file__).resolve().parent
E1, E2 = "1" * 32, "2" * 32
IMAGE, BOOT = "a" * 64, "b" * 64
JOB, WORK, PROOF = "c" * 64, "d" * 64, "e" * 64


def check(binary):
    prefix = ["qemu-arm"] if binary.suffix == ".arm" else []

    def call(root, *args, ok=True, reason=""):
        p = subprocess.run([*prefix, str(binary), str(root), *args],
                           capture_output=True, text=True, timeout=10)
        if ok:
            assert p.returncode == 0, (args, p.stderr)
        else:
            assert p.returncode == 2 and "HOLD:" in p.stderr, (args, p)
            if reason:
                assert reason in p.stderr, p.stderr
        return p.stdout.strip()

    with tempfile.TemporaryDirectory(prefix="g1-observe-test-") as temp:
        root = Path(temp) / "journal"
        root.mkdir(mode=0o700)
        assert call(root, "provision", "0" * 32, IMAGE, BOOT, "1") == "ok"
        call(root, "observe", "0" * 32, "261", "4dc10105", ok=False,
             reason="observation shape")
        assert call(root, "begin", E1, IMAGE, BOOT, "2") == "ok"
        assert "arm_observed=0" in call(root, "status")
        call(root, "observe", E1, "261", "4dc10104", ok=False,
             reason="observation mismatch")
        call(root, "reserve", E1, "260", "2", "exact-verified", JOB, WORK, PROOF)
        call(root, "observe", E1, "261", "4dc10105", ok=False,
             reason="unresolved delivery")
        call(root, "reply", E1, "1000", "ok-null")
        assert "next=1001 pending=0 records=4 segments=1 arm_observed=0" in call(root, "status")
        assert call(root, "observe", E1, "261", "4dc10105") == "ok"
        status = call(root, "status")
        assert "next=1001 pending=0 records=5 segments=1 arm_observed=261" in status, status
        call(root, "observe", E1, "261", "4dc10105", ok=False,
             reason="observation shape")
        call(root, "pool", E1, "3", ok=False, reason="retired pool actor")
        call(root, "reserve", E1, "261", "2", "exact-verified", JOB, WORK, "f" * 64,
             ok=False, reason="submit shape")
        assert call(root, "begin", E2, IMAGE, BOOT, "3") == "ok"
        assert "next=1001 pending=0 records=6 segments=1 arm_observed=0" in call(root, "status")
        call(root, "observe", E2, "262", "4dc10105", ok=False,
             reason="observation mismatch")
        assert call(root, "observe", E2, "262", "4dc10106") == "ok"
        assert "arm_observed=262" in call(root, "status")
        segment = root / "segment.000000"
        raw = segment.read_bytes()
        segment.write_bytes(raw[:-1] + bytes([raw[-1] ^ 1]))
        call(root, "status", ok=False, reason="record checksum")
        segment.write_bytes(raw[:-1])
        call(root, "status", ok=False, reason="torn record body")

        crashed = Path(temp) / "crashed"
        crashed.mkdir(mode=0o700)
        call(crashed, "provision", "0" * 32, IMAGE, BOOT, "1")
        call(crashed, "begin", E1, IMAGE, BOOT, "2")
        call(crashed, "begin", E2, IMAGE, BOOT, "3", ok=False,
             reason="previous epoch unobserved")
        assert "arm_observed=0" in call(crashed, "status")

        overlay = Path(temp) / "overlay"
        overlay.mkdir(mode=0o700)
        call(overlay, "provision", "0" * 32, IMAGE, BOOT, "1")
        call(overlay, "begin", E1, IMAGE, BOOT, "2")
        call(overlay, "observe", E1, "4", "4dc10404", ok=False,
             reason="observation mismatch")  # bit 10 is not a rescue bit
        call(overlay, "observe", E1, "4", "4dc10305", ok=False,
             reason="observation mismatch")  # wrong low-byte generation
        assert call(overlay, "observe", E1, "4", "4dc10304") == "ok"
        assert "arm_observed=4" in call(overlay, "status")


with tempfile.TemporaryDirectory(prefix="g1-observe-build-") as temp:
    native = compile_ledger(Path(temp) / "epoch-segmented-observe.host")
    check(native)
    print("OBSERVATION_TEST_PASS native")
    if os.environ.get("G1_ARM_CC") and shutil.which("qemu-arm"):
        arm = compile_ledger(Path(temp) / "epoch-segmented-observe.arm", arm=True)
        check(arm)
        print("OBSERVATION_TEST_PASS ARM-QEMU")
