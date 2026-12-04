"""Reproduce held G22 packages from the custom-firmware checkout's source only."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
BOOTSTRAP = REPO / "experimental/g22-bootstrap"
LOADER_SOURCE = REPO / "src/miner/native/custom-mcu-loader.c"
NATIVE_LOADER_SHA = "19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91"


def digest(data):
    return sha256(data).hexdigest()


def check_manifest(directory, *, checkout_text=False):
    for line in (directory / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines():
        expected, path = line.split("  ", 1)
        candidate = directory / path
        data = candidate.read_bytes()
        if checkout_text:
            data = data.replace(b"\r\n", b"\n")
        if digest(data) != expected:
            raise ValueError(f"source digest differs: {candidate}")


def check_profile(name, built, expected):
    validation = json.loads(built["validation.json"])
    differing = [path for path, value in expected["sha256"].items() if digest(built[path]) != value]
    if differing:
        raise ValueError(f"{name} artifact differs from the held package: {', '.join(differing)}")
    if validation != expected["validation"]:
        raise ValueError(f"{name} offline receipt differs from the held package")
    return validation


def write_profile(output, built):
    output.mkdir()
    for name, data in built.items():
        (output / name).write_bytes(data)
    manifest = "".join(f"{digest(data)}  {name}\n" for name, data in sorted(built.items()))
    (output / "SHA256SUMS").write_bytes(manifest.encode("ascii"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, help="new directory for verified artifacts, otherwise temporary only")
    parser.add_argument("--include-v6", action="store_true", help="also verify the held extended async v6 application")
    parser.add_argument("--include-v7", action="store_true", help="also verify the held v6 and watchdog v7 applications")
    args = parser.parse_args()
    check_manifest(HERE)
    # The existing bootstrap manifest pins repository LF text. Windows worktrees
    # can check out its headers, linker scripts and Python files with CRLF.
    check_manifest(BOOTSTRAP, checkout_text=True)
    if digest(LOADER_SOURCE.read_bytes()) != NATIVE_LOADER_SHA:
        raise ValueError("native loader source differs from the verified parser and write-loop baseline")
    expected = json.loads((HERE / "expected.json").read_bytes())
    first = runpy.run_path(str(HERE / "first_staged/build.py"))["build"]
    async_app = runpy.run_path(str(HERE / "source_async/build.py"))["build"]
    with tempfile.TemporaryDirectory(prefix="g22-source-staged-") as scratch:
        first_dir, async_dir = Path(scratch) / "loader-and-token", Path(scratch) / "source-async"
        first_dir.mkdir()
        async_dir.mkdir()
        first_stage = first(first_dir)
        results = {"first-staged": first_stage, "source-async": async_app(async_dir, first_stage)}
        if args.include_v6 or args.include_v7:
            sustained_dir = Path(scratch) / "source-async-v6"
            sustained_dir.mkdir()
            results["source-async-v6"] = async_app(sustained_dir, first_stage, runtime_version=6)
        if args.include_v7:
            watchdog_dir = Path(scratch) / "source-async-v7"
            watchdog_dir.mkdir()
            results["source-async-v7"] = async_app(watchdog_dir, first_stage, runtime_version=7)
        receipts = {name: check_profile(name, built, expected[name]) for name, built in results.items()}
        if args.output:
            args.output.mkdir()
            for name, built in results.items():
                write_profile(args.output / name, built)
    print(json.dumps(receipts, indent=2))


if __name__ == "__main__":
    main()
