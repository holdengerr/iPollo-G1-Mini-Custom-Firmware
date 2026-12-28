"""Portable source-only builder for the finite observation journal.

Build outputs go into a caller-selected directory; no executable is shipped.
The ARM build is optional and requires G1_ARM_CC to name a local compiler.
"""

from pathlib import Path
import os
import subprocess

HERE = Path(__file__).resolve().parent


def compile_ledger(output: Path, *, arm: bool = False) -> Path:
    output.parent.mkdir(parents=True, exist_ok=True)
    compiler = os.environ.get("G1_ARM_CC") if arm else os.environ.get("CC", "gcc")
    if not compiler:
        raise RuntimeError("set G1_ARM_CC for an optional ARM build")
    extra = (["-static", "-march=armv7-a", "-mfpu=neon-vfpv4",
              "-mfloat-abi=hard"] if arm else [])
    cmd = [compiler, "-O2", "-std=c11", "-Wall", "-Wextra", "-Werror",
           "-s", "-Wl,--build-id=none", *extra,
           str(HERE / "epoch_segmented_observe.c"), str(HERE / "sha256.c"),
           "-o", str(output)]
    subprocess.run(cmd, check=True, timeout=60)
    return output


if __name__ == "__main__":
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("output", type=Path)
    ap.add_argument("--arm", action="store_true")
    args = ap.parse_args()
    print(compile_ledger(args.output, arm=args.arm))
