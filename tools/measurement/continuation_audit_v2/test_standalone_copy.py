"""Regression for copying the V2 auditor without any workspace/repository path."""
from __future__ import annotations

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent


def test() -> None:
    with tempfile.TemporaryDirectory(prefix="g1-auditor-standalone-") as temp:
        root = Path(temp)
        isolated = root / "isolated"; isolated.mkdir()
        shutil.copy2(HERE / "audit_continue_v2.py", isolated / "audit_continue_v2.py")
        shutil.copytree(HERE / "hour_v3_lib", isolated / "hour_v3_lib",
                        ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
        receipts = root / "receipts"; receipts.mkdir()
        for name in ("cmd00.frames", "cmd01.frames", "cmd04.frames", "cmd05.frames", "uart.rx.raw"):
            (receipts / name).write_bytes(b"")
        events = root / "events.jsonl"
        events.write_text("".join(json.dumps(row) + "\n" for row in (
            dict(event="run_start", monotonic_ns=1),
            dict(event="work_window_end", monotonic_ns=2),
            dict(event="run_end", monotonic_ns=3, work_window_end_ns=2))), encoding="utf-8")
        # -I ignores PYTHONPATH/user site. cwd is outside the copied bundle.
        command = [sys.executable, "-I", str(isolated / "audit_continue_v2.py"),
                   str(receipts), str(events)]
        result = subprocess.run(command, cwd=root, capture_output=True, text=True)
        assert result.returncode == 0, result.stderr
        report = json.loads(result.stdout)
        assert report["schema"] == "g1mini-continuation-independent-audit-v1"
        assert report["cmd00_attempts"] == report["pool_accepted"] == 0
        assert report["accepted_difficulty_per_hour"] == "0"
        (isolated / "hour_v3_lib/proof.py").unlink()
        absent = subprocess.run(command, cwd=root, capture_output=True, text=True)
        assert absent.returncode != 0 and "adjacent pinned hour_v3_lib" in absent.stderr
    print("PASS: isolated copied auditor executes; missing adjacent proof dependency fails explicitly")


if __name__ == "__main__":
    test()
