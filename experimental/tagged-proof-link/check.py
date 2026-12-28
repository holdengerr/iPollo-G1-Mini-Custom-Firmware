"""Self-contained functional checks, with optional freestanding RV32I emulation."""
import argparse
from pathlib import Path
import subprocess
import tempfile


def check(compiler, rv_cc, qemu, rv_libgcc=None):
    here = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / "link-check"
        warnings = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
        core = ["wire.c", "mcu.c", "host.c", "stream.c"]

        def run(*args):
            subprocess.run(args, cwd=here, timeout=60, check=True)

        for opt in ("-O0", "-O2"):
            for test in ("test_link.c", "test_stream.c", "test_query.c", "test_observe.c"):
                run(compiler, *warnings, opt, "-no-pie", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", *core, "reader.c", test, "-o", exe)
                run(exe)
        if rv_cc:
            library = str(Path(rv_libgcc).resolve(strict=True)) if rv_libgcc else "-lgcc"
            run(rv_cc, *warnings, "-Os", "-march=rv32i", "-mabi=ilp32",
                "-mno-relax", "-msmall-data-limit=0", "-ffreestanding", "-fno-builtin",
                "-DGL_FREESTANDING_TEST", "-nostdlib", "-static",
                "-Wl,-e,_start,--no-relax,--build-id=none",
                *core, "test_link.c", "rv_test.c", library, "-o", exe)
            run(qemu, "-cpu", "rv32,m=false,c=false", exe)
            print("PASS RV32I endpoint tests")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--rv-cc", help="optional RV32I bare-metal C compiler with standard headers")
    parser.add_argument("--rv-libgcc", help="explicit RV32I/ILP32 support archive for the optional test")
    parser.add_argument("--qemu", default="qemu-riscv32")
    options = parser.parse_args()
    check(options.cc, options.rv_cc, options.qemu, options.rv_libgcc)
