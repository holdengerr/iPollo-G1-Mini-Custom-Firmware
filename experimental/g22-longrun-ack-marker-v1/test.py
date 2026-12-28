"""Repo-only build and generation-241 Timer3 ACK-marker regression."""

from hashlib import sha256
from pathlib import Path
import json
import os
import shutil
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PINNED_IMAGE = "89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840"
PINNED_LOADER = "cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866"
PINNED_RUNTIME = "af4bfaa0e3a02170e00bf8848c496dfeea80b456f8c183adef9b40b6598357f4"
PARENT_RUNTIME = "878b900ab2337e657f85f29c417fc64071a38c02abdaf4abaa3ef82ed44abb6b"
OLD = "if (s->core.phase == ASYNC_RUNNING || s->core.phase == ASYNC_ACK_PENDING) {"
NEW = ("if (s->core.phase == ASYNC_RUNNING ||\n"
       "            (s->core.phase == ASYNC_ACK_PENDING &&\n"
       "             s->core.generation <= 240u)) {")


def digest(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()


def linux(path: Path) -> str:
    return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)


def compile_and_run(source: bytes, should_pass: bool) -> None:
    with tempfile.TemporaryDirectory(prefix="g22-ack-marker-") as directory:
        work = Path(directory)
        (work / "async_runtime.c").write_bytes(source)
        shutil.copyfile(HERE / "generation_replay.c", work / "generation_replay.c")
        output = work / "replay"
        prefix = ["wsl", "-e"] if os.name == "nt" else []
        built = subprocess.run(
            [*prefix, "cc", "-O2", "-std=c11", "-I", linux(work),
             "-I", linux(HERE), linux(work / "generation_replay.c"),
             linux(HERE / "async_core.c"), "-o", linux(output)],
            capture_output=True, text=True, timeout=30)
        assert built.returncode == 0, built.stderr
        result = subprocess.run([*prefix, linux(output)], capture_output=True,
                                text=True, timeout=30)
        if should_pass:
            assert result.returncode == 0, result.stderr
            assert "PASS generations 239..250" in result.stdout
        else:
            assert result.returncode != 0
            assert "timer_result_stores == (gen <= 240u ? 1u : 0u)" in result.stderr


def main() -> None:
    source_rows = (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(source_rows) == 13
    for row in source_rows:
        expected, name = row.split("  ", 1)
        assert digest(HERE / name) == expected, name
    for args in (("--record",), ()):
        run = subprocess.run([sys.executable, "-B", str(HERE / "build.py"), *args],
                             cwd=HERE, capture_output=True, text=True, timeout=90)
        assert run.returncode == 0, run.stderr or run.stdout
    rows = (HERE / "build/SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(rows) == 18
    for row in rows:
        expected, name = row.split("  ", 1)
        assert digest(HERE / "build" / name) == expected, name
    assert digest(HERE / "build/Mini-G22.bin") == PINNED_IMAGE
    assert digest(HERE / "build/Mini-G22-Loader.bin") == PINNED_LOADER
    assert digest(HERE / "async_runtime.c") == PINNED_RUNTIME
    assert (HERE / "async_runtime.c").read_bytes() == (HERE / "build/async_runtime.c").read_bytes()
    source = (HERE / "async_runtime.c").read_text(encoding="ascii")
    assert source.count(NEW) == 1 and OLD not in source
    baseline = source.replace(NEW, OLD).encode("ascii")
    assert sha256(baseline).hexdigest() == PARENT_RUNTIME
    metadata = json.loads((HERE / "build/validation.json").read_text(encoding="ascii"))
    assert metadata["async_max_work"] == 65535
    assert metadata["ack_pending_timer3_full_generation_marker_preserved_from"] == 241
    assert metadata["app_end"] == "0x140cc"
    assert metadata["session_end"] == "0x466c"
    assert metadata["crc_quartet"] == ["1d74f0c0", "8498c803", "2c00f8e9", "f51438fe"]
    compile_and_run(baseline, should_pass=False)
    compile_and_run(source.encode("ascii"), should_pass=True)
    print("PASS 13 source pins, repo-only build parity, 18 artifact hashes, parent gen241 failure, candidate gen239..250")


if __name__ == "__main__":
    main()
