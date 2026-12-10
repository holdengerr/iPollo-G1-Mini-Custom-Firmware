"""Reproduce the reviewed ARMv7 binaries in temporary directories only.

Requires the GNU 15.2 arm-none-linux-gnueabihf toolchain. No binary is kept in
this source export. Pass --cc /path/to/arm-none-linux-gnueabihf-gcc.
"""
from __future__ import annotations

import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCES = {
    "batch_proof_gate.c": "bb7c12faf818ce577a74117c64769e64ea727979d30a07212cecd94c99b96035",
    "bounded_batch_exec.c": "68eee136a5385de6ca364167b22decb5de46c5a8d0b07357ad7fca28c20828b3",
    "proof_gate.c": "7b5760fba7169176526ba7c2f2a9dc73c53d9f7252ed315675f8dd25714a2f96",
    "proof_math.c": "d87c6c102b36230609a54e1b47978ec33aecc7ca2c93e439d92565032c93c8f6",
    "stage_d_host_math.h": "e007f55f2140e7abba93de4c247896ea3d0bc6be9f4bd2c88bcb0d75a8e59206",
}
EXPECTED = {
    "batch_proof_gate.arm": "eb1e28842a8e583882d24b3a1a8c662cb5ea5971893549522b2c963f03581a40",
    "bounded_batch_exec.arm": "65dc379ff39a4f18d5a60226439325358afb2ce0e3d9891f386b84add7a20469",
}
FLAGS = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-static", "-s",
         "-fno-ident", "-Wl,--build-id=none", "-march=armv7-a",
         "-mfpu=neon-vfpv4", "-mfloat-abi=hard"]


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cc", required=True, help="GNU 15.2 ARM hard-float gcc executable")
    args = parser.parse_args()
    for name, expected in SOURCES.items():
        assert sha256((HERE / name).read_bytes()).hexdigest() == expected, name
    cases = (
        ("batch_proof_gate.arm", ["batch_proof_gate.c", "proof_math.c"], ["-I", str(HERE)]),
        ("bounded_batch_exec.arm", ["bounded_batch_exec.c"], []),
    )
    for name, sources, extra in cases:
        with tempfile.TemporaryDirectory() as first, tempfile.TemporaryDirectory() as second:
            outputs = [Path(first) / name, Path(second) / name]
            for out in outputs:
                subprocess.run([args.cc, *FLAGS, *extra, *(str(HERE / s) for s in sources),
                                "-o", str(out)], check=True)
            payload = outputs[0].read_bytes()
            assert payload == outputs[1].read_bytes(), f"nondeterministic {name}"
            digest = sha256(payload).hexdigest()
            assert digest == EXPECTED[name], f"unexpected {name}: {digest}"
            print(f"{name}: {len(payload)} bytes sha256={digest}")


if __name__ == "__main__":
    main()
