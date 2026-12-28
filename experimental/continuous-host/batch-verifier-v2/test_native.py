"""Synthetic native smoke for failure behavior; never uses private proof frames."""
from __future__ import annotations

import argparse
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", default="cc")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temporary:
        tmp = Path(temporary)
        gate, supervisor = tmp / "batch-gate", tmp / "batch-supervisor"
        common = [args.cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-I", str(HERE)]
        subprocess.run([*common, str(HERE / "batch_proof_gate.c"), str(HERE / "proof_math.c"),
                        "-o", str(gate)], check=True)
        subprocess.run([*common, str(HERE / "bounded_batch_exec.c"), "-o", str(supervisor)], check=True)
        result, work, short = tmp / "result", tmp / "work", tmp / "short"
        result.write_bytes(bytes(186)); work.write_bytes(bytes(260)); short.write_bytes(bytes(259))
        good = subprocess.run([str(supervisor), "5000", "256", str(gate), str(result), str(work)],
                              capture_output=True, text=True, timeout=8)
        assert good.returncode == 0 and good.stdout == "checked=1 matches=0x0000\n", good
        bad = subprocess.run([str(supervisor), "5000", "256", str(gate), str(result), str(short)],
                             capture_output=True, text=True, timeout=8)
        assert bad.returncode == 20 and bad.stdout == "", bad
        over = subprocess.run([str(supervisor), "5000", "256", str(gate), str(result),
                               *([str(work)] * 17)], capture_output=True, text=True, timeout=8)
        assert over.returncode == 20 and over.stdout == "", over
    print("BATCH_NATIVE_SYNTHETIC_PASS")


if __name__ == "__main__":
    main()
