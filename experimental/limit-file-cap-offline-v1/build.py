#!/usr/bin/env python3
"""Reproduce the reviewed 644-byte ARM helper; never stage it on a target."""

from __future__ import annotations

from hashlib import sha256
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SOURCE = HERE / "limit_file_exec_small.c"
SOURCE_SHA = "07c4cb7be0f4a0a0cd73ae61c4ae32f383480f1d0940707ddab0c53147899576"
ARM_SHA = "635c7ceab2998d90977ea20599cf2c5bd59945b112b17906b57f21ed9e381496"
GCC_SHA = "0af12d35ae846a493129c7971ac87839951b0016ff194f411f4f057fb3dd0fa0"
LD_SHA = "e3ce325a1925f91f749bb7ba741df76cd7c0834cf14d2915f38dce4dc2437e7e"
FLAGS = (
    "-nostdlib",
    "-static",
    "-Os",
    "-s",
    "-fno-stack-protector",
    "-fno-pic",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wl,-e,_start",
    "-Wl,--build-id=none",
)


def digest(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()


def compiler() -> Path:
    selected = os.environ.get("ARM_CC") or shutil.which("arm-none-linux-gnueabihf-gcc")
    if not selected:
        raise RuntimeError("ARM_CC must name the pinned ARM GNU 15.2 compiler")
    gcc = Path(selected).resolve()
    ld = gcc.with_name("arm-none-linux-gnueabihf-ld")
    if digest(gcc) != GCC_SHA or digest(ld) != LD_SHA:
        raise RuntimeError("compiler or linker bytes differ from reviewed build")
    return gcc


def compile_once(output: Path) -> None:
    if digest(SOURCE) != SOURCE_SHA:
        raise RuntimeError("reviewed source bytes changed")
    subprocess.run(
        [str(compiler()), *FLAGS, str(SOURCE), "-o", str(output)], check=True
    )
    if output.stat().st_size != 644 or digest(output) != ARM_SHA:
        raise RuntimeError("rebuilt ARM helper differs from reviewed 644-byte image")


def main() -> None:
    with tempfile.TemporaryDirectory(prefix="g1-offline-cap-build-") as temp:
        a, b = (Path(temp) / name for name in ("first.arm", "second.arm"))
        compile_once(a)
        compile_once(b)
        if a.read_bytes() != b.read_bytes():
            raise RuntimeError("nondeterministic ARM build")
    print("PASS pinned source, toolchain and two deterministic 644-byte ARM builds")


if __name__ == "__main__":
    main()
