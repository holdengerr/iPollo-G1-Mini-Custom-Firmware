"""Build a host library or run synthetic checks in a temporary Linux directory."""
import argparse
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory

BASE = Path(__file__).resolve().parent
HEADERS = BASE.parent / "continuous-host/batch-verifier-v2"
SOURCES = sorted((BASE / "src").glob("*.c")) + [BASE / "protocol/wire.c"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", default="", help="optional Cortex-A7 cross toolchain prefix")
    parser.add_argument("--archive", type=Path, help="write a new uninstrumented library instead of testing")
    parser.add_argument("--qemu", default="qemu-arm")
    args = parser.parse_args()
    flags = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-pthread",
             "-Isrc", "-Iprotocol", "-I", HEADERS]
    runner = []
    if args.prefix:
        flags += ["-mcpu=cortex-a7", "-marm", "-mfloat-abi=hard"]
        if not args.archive:
            flags.append("-static")
            runner = [args.qemu, "-cpu", "cortex-a7"]
    elif not args.archive:
        flags += ["-no-pie", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
    with TemporaryDirectory() as folder:
        tmp = Path(folder)
        cc = args.prefix + "gcc"
        if args.archive:
            objects = []
            for src in SOURCES:
                obj = tmp / (src.stem + ".o")
                sp.run([cc, *flags, "-c", src, "-o", obj], cwd=BASE, check=True, timeout=60)
                objects.append(obj)
            library = tmp / "libg1scheduler.a"
            sp.run([args.prefix + "ar", "rcsD", library, *objects], check=True, timeout=30)
            with args.archive.open("xb") as out:
                out.write(library.read_bytes())
            return

        # Mark the precise point after the first successful input poll.
        # Only the fixture's evidence callback injects replacement traffic.
        src = BASE / "src/reactor.c"
        point = "        int ready=poll(in,2,0);"
        text = src.read_text()
        if text.count(point) != 1:
            raise ValueError("unexpected output gate")
        marked = tmp / "reactor.c"
        marked.write_text(text.replace(point, point + "\n        extern void polled(void); if (!ready) polled();"))
        exe = tmp / "test"
        sp.run([cc, *flags, "-DSCHEDULER_FIXTURE", "-DWRITER=1", "-Wl,--wrap=send",
                *(marked if p == src else p for p in SOURCES), "tests/schedule.c", "-o", exe],
               cwd=BASE, check=True, timeout=90)
        sp.run([*runner, exe], cwd=tmp, check=True, timeout=60)
        # A separate test double and no poll marker or send wrapper.
        stage = tmp / "stage"
        sp.run([cc, *flags, "-DSCHEDULER_FIXTURE", *SOURCES, "tests/stage.c", "-o", stage],
               cwd=BASE, check=True, timeout=90)
        sp.run([*runner, stage], cwd=tmp, check=True, timeout=60)
        paired = tmp / "paired"
        sp.run([cc, *flags, "-DSCHEDULER_FIXTURE", "-Wl,--wrap=fsync", *SOURCES,
                "tests/paired.c", "-o", paired], cwd=BASE, check=True, timeout=90)
        sp.run([*runner, paired], cwd=tmp, check=True, timeout=60)
        print("PASS host scheduler")


if __name__ == "__main__":
    main()
