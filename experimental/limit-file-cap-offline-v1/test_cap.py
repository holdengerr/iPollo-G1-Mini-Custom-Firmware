#!/usr/bin/env python3
"""ARM/QEMU-only synthetic behavior tests for the experimental file cap."""

from __future__ import annotations

import os
from pathlib import Path
import subprocess
import tempfile
import unittest

from build import compile_once


class CapHelper(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="g1-offline-cap-test-")
        cls.binary = Path(cls.temp.name) / "helper.arm"
        compile_once(cls.binary)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def invoke(
        self, *args: str, env: dict[str, str] | None = None
    ) -> subprocess.CompletedProcess:
        return subprocess.run(
            ["qemu-arm", str(self.binary), *args],
            env=env,
            capture_output=True,
            timeout=10,
        )

    def test_exact_five_wrapper_caps(self):
        for cap in (4096, 16384, 65536, 1048576, 1310720):
            with self.subTest(cap=cap):
                self.assertEqual(self.invoke(str(cap), "/bin/true").returncode, 0)

    def test_bad_caps_and_relative_child_rejected(self):
        for bad in (
            "",
            "0",
            "04096",
            "-1",
            "4097",
            "1048577",
            "1310721",
            "999999999999999999999",
            "16384x",
        ):
            with self.subTest(bad=bad):
                self.assertEqual(self.invoke(bad, "/bin/true").returncode, 2)
        self.assertEqual(self.invoke("4096", "relative").returncode, 2)

    def test_child_exit_and_environment(self):
        self.assertEqual(self.invoke("4096", "/nonexistent/child").returncode, 127)
        self.assertEqual(self.invoke("4096", "/bin/sh", "-c", "exit 42").returncode, 42)
        env = dict(os.environ, G1_SMALL_CAP_TEST="passed")
        self.assertEqual(
            self.invoke(
                "4096", "/bin/sh", "-c", 'test "$G1_SMALL_CAP_TEST" = passed', env=env
            ).returncode,
            0,
        )

    def test_file_size_ceiling(self):
        with tempfile.TemporaryDirectory(prefix="g1-offline-cap-write-") as temp:
            path = Path(temp) / "data"
            for count, success in ((4097, False), (4096, True)):
                command = (
                    "python3 -c 'f=open(\""
                    + str(path)
                    + '","wb"); f.write(b"X"*'
                    + str(count)
                    + "); f.flush()'"
                )
                result = self.invoke("4096", "/bin/sh", "-c", command)
                self.assertEqual(result.returncode == 0, success)
                self.assertEqual(path.stat().st_size, 4096)


if __name__ == "__main__":
    unittest.main()
