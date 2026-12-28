import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BUILD = HERE / ".build"
BASE_SOURCE = ROOT / "experimental/fixtures/custom-mcu-loader-v1.2.1.c"
SEALS = fcntl.F_SEAL_WRITE | fcntl.F_SEAL_GROW | fcntl.F_SEAL_SHRINK | fcntl.F_SEAL_SEAL


class LoaderFd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        BUILD.mkdir(exist_ok=True)
        subprocess.run(["gcc", "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(BUILD / "baseline.x86"), str(BASE_SOURCE)], check=True)
        subprocess.run(["gcc", "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(BUILD / "loader-fd-v3.x86"), str(HERE / "custom-mcu-loader-fd-v3.c")], check=True)
        subprocess.run(["gcc", "-shared", "-fPIC", "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(BUILD / "fake_i2c.so"), str(HERE / "fake_i2c.c"), "-ldl"], check=True)
        cls.tmp = tempfile.TemporaryDirectory(prefix="g1-loader-fd-test-")
        cls.fw = Path(cls.tmp.name) / "fw"
        cls.fw.mkdir()
        (cls.fw / "Mini-G22.bin").write_bytes(bytes(range(16)) + bytes(240) + bytes(range(16, 32)))
        (cls.fw / "Mini-G22.txt").write_text("0x100\n0x110\n0x0\n0x10\n")
        (cls.fw / "Mini-G22-Loader.bin").write_bytes(bytes(range(32, 64)))
        (cls.fw / "Mini-G22-Loader.txt").write_text("0x1000\n0x1010\n0x1010\n0x1020\n")
        p = subprocess.run([str(BUILD / "baseline.x86"), "--status", "--bus", "99", "--firmware-dir", str(cls.fw)], capture_output=True, text=True)
        m = re.search(r"expected app_code=(0x[0-9a-f]+) app_data=(0x[0-9a-f]+) loader_code=(0x[0-9a-f]+) loader_data=(0x[0-9a-f]+)", p.stdout)
        assert m, p.stdout + p.stderr
        cls.crcs = dict(zip(("G1_FAKE_APP_CODE_CRC", "G1_FAKE_APP_DATA_CRC", "G1_FAKE_LOADER_CODE_CRC", "G1_FAKE_LOADER_DATA_CRC"), m.groups()))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def invoke(self, exe, *, fd=None, expected=None, receipt=None, log="trace", fail=None, extra_env=None):
        env = dict(os.environ, LD_PRELOAD=str(BUILD / "fake_i2c.so"), G1_FAKE_I2C_LOG=str(Path(self.tmp.name) / log), **self.crcs)
        if extra_env:
            env.update(extra_env)
        if fail is not None:
            env["G1_FAKE_FAIL_AFTER_WRITES"] = str(fail)
        cmd = [str(BUILD / exe), "--bus", "0", "--load", "--app-mode-load", "--force-load", "--stock-write-compat", "--firmware-dir", str(self.fw), "--quiet"]
        kwargs = {}
        if fd is not None:
            cmd += ["--app-fd", str(fd), "--app-open-receipt", str(receipt), "--expected-app-sha256", expected]
            kwargs["pass_fds"] = (fd,)
        result = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=20, **kwargs)
        trace_path = Path(self.tmp.name) / log
        return result, trace_path.read_bytes() if trace_path.exists() else b""

    def sealed_app(self):
        data = (self.fw / "Mini-G22.bin").read_bytes()
        fd = os.memfd_create("pinned-app", os.MFD_ALLOW_SEALING)
        os.write(fd, data)
        fcntl.fcntl(fd, fcntl.F_ADD_SEALS, SEALS)
        return fd, data

    def test_transfer_same_bytes_and_crc(self):
        base, btrace = self.invoke("baseline.x86", log="base-normal")
        fd, data = self.sealed_app()
        try:
            receipt = Path(self.tmp.name) / "normal.receipt"
            new, ntrace = self.invoke("loader-fd-v3.x86", fd=fd, expected=hashlib.sha256(data).hexdigest(), receipt=receipt, log="new-normal")
        finally:
            os.close(fd)
        self.assertEqual(base.returncode, 0, base.stderr)
        self.assertEqual(new.returncode, 0, new.stderr)
        self.assertEqual(btrace, ntrace)
        self.assertIn("crc want app_code=" + self.crcs["G1_FAKE_APP_CODE_CRC"], new.stdout)
        r = json.loads(receipt.read_bytes())
        self.assertEqual(r["opened_sha256"], hashlib.sha256(data).hexdigest())
        self.assertEqual(r["opened_bytes"], len(data))
        self.assertTrue(r["sealed_fd"])

    def test_default_path_mode_parity(self):
        original, original_trace = self.invoke("baseline.x86", log="default-original")
        candidate, candidate_trace = self.invoke("loader-fd-v3.x86", log="default-candidate")
        self.assertEqual(original.returncode, 0, original.stderr)
        self.assertEqual(candidate.returncode, 0, candidate.stderr)
        self.assertEqual(candidate_trace, original_trace)
        self.assertEqual(candidate.stdout, original.stdout)

    def test_path_swap_after_memfd_snapshot(self):
        fd, data = self.sealed_app()
        baseline, original_trace = self.invoke("baseline.x86", log="swap-baseline")
        self.assertEqual(baseline.returncode, 0, baseline.stderr)
        old = self.fw / "Mini-G22.bin"
        swapped = self.fw / "swap.bin"
        swapped.write_bytes(b"X" * len(data))
        os.replace(swapped, old)
        try:
            receipt = Path(self.tmp.name) / "swap.receipt"
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd, expected=hashlib.sha256(data).hexdigest(), receipt=receipt, log="swap-trace")
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(json.loads(receipt.read_bytes())["opened_sha256"], hashlib.sha256(data).hexdigest())
            self.assertEqual(trace, original_trace)
        finally:
            os.close(fd)
            old.write_bytes(data)

    def test_interrupted_transfer_opened_only(self):
        fd, data = self.sealed_app()
        try:
            receipt = Path(self.tmp.name) / "interrupted.receipt"
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd, expected=hashlib.sha256(data).hexdigest(), receipt=receipt, log="interrupted-trace", fail=20)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("firmware load/verify failed", result.stderr)
            self.assertTrue(receipt.exists())
            self.assertEqual(json.loads(receipt.read_bytes())["opened_sha256"], hashlib.sha256(data).hexdigest())
            self.assertEqual(len(trace), 20 * 8)
            self.assertNotIn("stage=verify result=ok", result.stderr)
        finally:
            os.close(fd)

    def test_wrong_expected_fails_before_i2c(self):
        fd, data = self.sealed_app()
        try:
            receipt = Path(self.tmp.name) / "wrong.receipt"
            result, _ = self.invoke("loader-fd-v3.x86", fd=fd, expected="0" * 64, receipt=receipt, log="wrong-trace")
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(receipt.exists())
            self.assertIn("SHA-256 mismatch", result.stderr)
        finally:
            os.close(fd)

    def test_unsealed_fd_rejected_before_i2c(self):
        data = (self.fw / "Mini-G22.bin").read_bytes()
        fd = os.memfd_create("unsealed-app", os.MFD_ALLOW_SEALING)
        os.write(fd, data)
        try:
            receipt = Path(self.tmp.name) / "unsealed.receipt"
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd, expected=hashlib.sha256(data).hexdigest(), receipt=receipt, log="unsealed-trace")
            self.assertNotEqual(result.returncode, 0)
            self.assertFalse(receipt.exists())
            self.assertEqual(trace, b"")
        finally:
            os.close(fd)

    def test_existing_receipt_rejected_before_i2c(self):
        fd, data = self.sealed_app()
        try:
            receipt = Path(self.tmp.name) / "existing.receipt"
            receipt.write_text("prior receipt\n")
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd, expected=hashlib.sha256(data).hexdigest(), receipt=receipt, log="existing-trace")
            self.assertNotEqual(result.returncode, 0)
            self.assertEqual(receipt.read_text(), "prior receipt\n")
            self.assertEqual(trace, b"")
        finally:
            os.close(fd)

    def test_relative_receipt_rejected_before_i2c(self):
        fd, data = self.sealed_app()
        try:
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd,
                                        expected=hashlib.sha256(data).hexdigest(),
                                        receipt="relative-open.receipt", log="relative-trace")
            self.assertEqual(result.returncode, 2)
            self.assertIn("requires an absolute path", result.stderr)
            self.assertEqual(trace, b"")
            self.assertFalse(Path("relative-open.receipt").exists())
        finally:
            os.close(fd)

    def test_symlink_parent_rejected_before_i2c(self):
        fd, data = self.sealed_app()
        real = Path(self.tmp.name) / "real-parent"
        real.mkdir()
        link = Path(self.tmp.name) / "parent-link"
        link.symlink_to(real, target_is_directory=True)
        try:
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd,
                                        expected=hashlib.sha256(data).hexdigest(),
                                        receipt=link / "opened.receipt", log="symlink-trace")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("parent or publication unsafe", result.stderr)
            self.assertEqual(trace, b"")
            self.assertFalse((real / "opened.receipt").exists())
        finally:
            os.close(fd)

    def test_parent_rename_between_create_and_fsync_rejected(self):
        fd, data = self.sealed_app()
        parent = Path(self.tmp.name) / "parent-before"
        moved = Path(self.tmp.name) / "parent-after"
        parent.mkdir()
        try:
            result, trace = self.invoke("loader-fd-v3.x86", fd=fd,
                                        expected=hashlib.sha256(data).hexdigest(),
                                        receipt=parent / "opened.receipt", log="rename-trace",
                                        extra_env={"G1_FAKE_RENAME_PARENT_FROM": str(parent),
                                                   "G1_FAKE_RENAME_PARENT_TO": str(moved)})
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("parent or publication unsafe", result.stderr)
            self.assertEqual(trace, b"")
            self.assertTrue(moved.is_dir())
            self.assertFalse((moved / "opened.receipt").exists())
        finally:
            os.close(fd)


if __name__ == "__main__":
    unittest.main()
