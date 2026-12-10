"""Repo-native exact PR21 versus parser-v2 source and image contract."""
from hashlib import sha256
from pathlib import Path
import difflib
import json
import os
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "g22-longrun-ack-marker-v1" / "async_runtime.c"
BASELINE_SHA = "af4bfaa0e3a02170e00bf8848c496dfeea80b456f8c183adef9b40b6598357f4"
RUNTIME_SHA = "5db6d199fb71e496ce83e7490c5bfe4764beccda909b13a9b9fb7204269118bf"
IMAGE_SHA = "b8ba7b2aadcd0acca46625489dd10f2c3afb6cb7cef68cebda31730786c206ff"
LOADER_SHA = "cc592d594061067830872078cd8e3854a04c113af011fb104b6b01ec7bd6a866"

def digest(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()

def linux(path: Path) -> str:
    return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)

def replay(runtime: Path, optimization: str) -> dict[str, str]:
    with tempfile.TemporaryDirectory(prefix="g1m-parser-v2-") as folder:
        root = Path(folder)
        for name in ("rx_replay.c", "generation_replay.c"):
            (root / name).write_bytes((HERE / name).read_bytes())
        (root / "async_runtime.c").write_bytes(runtime.read_bytes())
        exe = root / "rx_replay"
        prefix = ["wsl", "-e"] if os.name == "nt" else []
        cmd = [*prefix, "cc", optimization, "-std=c11", "-Wall", "-Wextra", "-Werror",
               "-I", linux(root), "-I", linux(HERE), linux(root / "rx_replay.c"),
               linux(HERE / "async_core.c"), "-o", linux(exe)]
        built = subprocess.run(cmd, capture_output=True, text=True, timeout=45)
        assert built.returncode == 0, built.stderr
        result = subprocess.run([*prefix, linux(exe)], capture_output=True, text=True, timeout=45)
        assert result.returncode == 0, result.stderr
        return {line.split(" ", 1)[0]: line for line in result.stdout.splitlines()}

def main() -> None:
    assert digest(PARENT) == BASELINE_SHA
    assert digest(HERE / "async_runtime.c") == RUNTIME_SHA
    diff = "".join(difflib.unified_diff(
        PARENT.read_text(encoding="ascii").splitlines(keepends=True),
        (HERE / "async_runtime.c").read_text(encoding="ascii").splitlines(keepends=True),
        fromfile="PR21/async_runtime.c", tofile="v2/async_runtime.c"))
    assert (HERE / "SOURCE_DIFF.txt").read_text(encoding="ascii") == diff
    rows = (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(rows) == 15
    for row in rows:
        expected, name = row.split("  ", 1)
        assert digest(HERE / name) == expected, name
    for args in (("--record",), ()):
        run = subprocess.run([sys.executable, "-B", str(HERE / "build.py"), *args],
                             cwd=HERE, capture_output=True, text=True, timeout=120)
        assert run.returncode == 0, run.stderr or run.stdout
    artifacts = (HERE / "build/SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(artifacts) == 18
    for row in artifacts:
        expected, name = row.split("  ", 1)
        assert digest(HERE / "build" / name) == expected, name
    assert digest(HERE / "build/Mini-G22.bin") == IMAGE_SHA
    assert digest(HERE / "build/Mini-G22-Loader.bin") == LOADER_SHA
    metadata = json.loads((HERE / "build/validation.json").read_text(encoding="ascii"))
    assert metadata["app_end"] == "0x141dc"
    assert metadata["session_end"] == "0x466c"
    assert metadata["crc_quartet"] == ["b1d2dc0b", "8498c803", "2c00f8e9", "f51438fe"]
    assert metadata["native_packet_count"] == 4357
    for opt in ("-O0", "-O2"):
        old, new = replay(PARENT, opt), replay(HERE / "async_runtime.c", opt)
        assert old["normal"] == new["normal"]
        assert old["normal"].startswith("normal generation=1 phase=1 writes=86 trace=")
        for key in ("overlap", "truncated_259", "truncated_258", "truncated_257",
                    "embedded_prefix", "two_embedded_headers"):
            assert "generation=0" in old[key] and "generation=1" in new[key], (opt, key)
        assert old["ack_overlap"] == "ack_overlap phase=2 generation=1"
        assert new["ack_overlap"] == "ack_overlap phase=0 generation=1"
        assert old["phase_boundary_before"].endswith("buffered=0 expected=0")
        assert new["phase_boundary_before"].endswith("buffered=10 expected=260")
        assert new["phase_boundary_after"] == "phase_boundary_after phase=0 buffered=0 expected=0"
        assert new["partial_header_transition"] == "partial_header_transition phase=0 generation=1"
        assert old["valid_embedded_header"] == new["valid_embedded_header"]
    print("PASS source pins, deterministic 18-artifact build, exact v2 image, -O0/-O2 parser recovery and ACK")

if __name__ == "__main__":
    main()
