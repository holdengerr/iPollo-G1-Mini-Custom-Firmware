"""Offline replay of the integrated GPIO loop and isolated bundle filter.

Run python3 tests/fan-samples.py on Linux with a sanitizer-capable cc.
Set ARM_CC to a static ARM Linux compiler to also run the fixture on qemu-arm.
The ordinary release builder keeps the previous prebuilt helper. The explicit
BUILD_FANTACH_FROM_SOURCE=1 option is for separate image and timing qualification.
"""

import os
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
SHELL = (ROOT / "src/openwrt/bin/v028-g1m-support-bundle.sh").read_text()
FILTER = SHELL[SHELL.index("# Only source builds") : SHELL.index("sanitize_json /tmp/")]
FILTER = FILTER.replace("/usr/bin/g1-fan-samples", "./g1-fan-samples")
SOURCE = ROOT / "src/miner/native/custom-fantach.c"


def build_reporter(d, compiler):
    code = SOURCE.read_text().replace('DEFAULT_OUTPUT ".samples"', '"input"')
    code = code.replace("st.st_uid != 0", "st.st_uid != getuid()")
    code = code.replace("int64_t now = boot_ms();",
                        'int64_t now = 1000LL * atoi(getenv("TEST_TIME"));')
    sp.run([*compiler, "-x", "c", "-", "-o", d / "g1-fan-samples"],
           input=code.encode(), check=True)


def check_filter(d, first, second):
    src = d / "input"

    def collect(expected, up=103):
        env = dict(os.environ, TEST_TIME=str(up))
        (d / "fan-samples.txt").unlink(missing_ok=True)
        sp.run(["sh", "-ec", "WORK_DIR=.\n" + FILTER], cwd=d, env=env, timeout=3, check=True)
        result = (d / "fan-samples.txt").read_text()
        if expected == "fresh":
            assert result.startswith("status=fresh ") and len(result.splitlines()) == 5
        else:
            assert result == f"status={expected}\n", result
        return result

    collect("missing")
    build_reporter(d, ["cc", *flags, "-fsanitize=address,undefined", "-no-pie"])
    collect("missing")
    src.symlink_to("sample1")
    collect("invalid")
    src.unlink()
    os.mkfifo(src)
    collect("invalid")
    src.unlink()
    src.write_bytes(first)
    src.chmod(0o600)
    os.link(src, d / "another")
    collect("invalid")
    (d / "another").unlink()
    src.chmod(0o644)
    collect("invalid")
    src.chmod(0o600)
    collect("stale", 107)
    collect("invalid", 100)
    assert "high=999 pairs=998 rises=0" in collect("fresh", 106)
    src.write_bytes(second)
    assert "seek_failed=2 read_failed=1 malformed=1" in collect("fresh")
    for invalid in (
        second[:-1],
        first.replace(b"500 500 1000 500 500", b"500 500 1000 0 0"),
        second.replace(b"1 2 ", b"1 4294967296 "),
        second.replace(b"1 2 ", b"1 0 "),
        second + b"extra\n",
        second.replace(b"4", b"\x00"),
        b"0" * 513,
        second.replace(b"993", b"1001"),
        second.replace(b"16 ", b"19 "),
        second.replace(b"993", b"0993"),
        second.replace(b"996", b"9977"),
        second.replace(b"993", b"999"),
        second.replace(b"1 2 ", b"2 2 "),
    ):
        src.write_bytes(invalid)
        collect("invalid")


def check_loop(d, exe, fail=False):
    d.mkdir()
    env = dict(os.environ)
    if fail:
        env["FAIL_SECOND"] = "1"
    sp.run([exe], cwd=d, env=env, timeout=10, check=True)
    assert (d / "rpm1").read_bytes() == b"101 0 25 12500 0 0 1 500 0\n"
    assert (d / "rpm2").read_bytes() == b"102 0 0 0 50 0 0 0 2\n"
    side = d / "custom-fan-rpm.txt.samples"
    assert side.stat().st_mode & 0o777 == 0o600
    assert not list(d.glob("*.samples.*"))
    first = (d / "sample1").read_bytes()
    assert first.splitlines() == [
        b"1 1 101 1000",
        b"17 7 0 0 0 0 0 1000 0 0 0",
        b"16 0 0 999 998 0 0 0 0 1 0",
        b"21 0 500 500 1000 500 500 0 0 0 0",
        b"20 0 1000 0 1000 0 1 0 0 0 0",
    ]
    if fail:
        assert side.read_bytes() == first and not (d / "sample2").exists()
    else:
        second = side.read_bytes()
        assert second.splitlines() == [
            b"1 2 102 1000",
            b"17 7 0 0 0 0 0 1000 0 0 0",
            b"16 0 1000 0 1000 0 1 0 0 0 0",
            b"21 0 1000 0 1000 0 0 0 0 0 0",
            b"20 0 993 4 996 0 1 0 2 1 1",
        ]
        check_filter(d, first, second)


with TemporaryDirectory() as tmp:
    base = Path(tmp)
    flags = ["-O2", "-Wall", "-Wextra", "-Werror"]
    exe = base / "fixture"
    sp.run(
        [
            "cc",
            *flags,
            "-fsanitize=address,undefined",
            "-no-pie",
            ROOT / "tests/fan-samples.c",
            "-o",
            exe,
        ],
        check=True,
    )
    check_loop(base / "ok", exe)
    check_loop(base / "failure", exe, True)
    print("PASS synthetic GPIO, nine fields, atomic updates and support filter")
    if os.environ.get("ARM_CC"):
        arm = [os.environ["ARM_CC"], *flags, "-static", "-s"]
        sp.run(
            [
                *arm,
                ROOT / "src/miner/native/custom-fantach.c",
                "-o",
                base / "custom-fantach",
            ],
            check=True,
        )
        sp.run([*arm, ROOT / "tests/fan-samples.c", "-o", exe], check=True)
        (base / "arm").mkdir()
        sp.run(["qemu-arm", "-cpu", "cortex-a7", exe], cwd=base / "arm", check=True)
        for name in ("rpm1", "rpm2", "sample1", "sample2"):
            assert (base / "ok" / name).read_bytes() == (
                base / "arm" / name
            ).read_bytes()
        build_reporter(base / "arm", arm)
        (base / "arm/input").write_bytes((base / "arm/sample2").read_bytes())
        (base / "arm/input").chmod(0o600)
        def report(prefix, directory):
            return sp.check_output([*prefix, "./g1-fan-samples"],
                                   cwd=base / directory, timeout=5,
                                   env=dict(os.environ, TEST_TIME="103"))
        (base / "ok/input").write_bytes((base / "ok/sample2").read_bytes())
        native = report([], "ok")
        assert native.startswith(b"status=fresh ")
        assert report(["qemu-arm", "-cpu", "cortex-a7"], "arm") == native
        print("PASS static ARM build and Cortex-A7 fixture parity")
