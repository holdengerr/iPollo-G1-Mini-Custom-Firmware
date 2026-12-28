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
LOADER_SOURCE = REPO / "experimental/fixtures/custom-mcu-loader-v1.2.1.c"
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
    parser.add_argument("--include-v8", action="store_true", help="verify all held profiles through hour-v8")
    parser.add_argument("--include-loader-entry", action="store_true",
                        help="also verify the held source-loader entry control")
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
        last_version = max((version for version, enabled in ((6, args.include_v6), (7, args.include_v7),
                                                              (8, args.include_v8)) if enabled), default=5)
        for version in range(6, last_version + 1):
            profile = f"source-async-v{version}"
            profile_dir = Path(scratch) / profile
            profile_dir.mkdir()
            results[profile] = async_app(profile_dir, first_stage, runtime_version=version)
        if args.include_loader_entry:
            entry_build = runpy.run_path(str(HERE / "loader_entry_v1/build.py"))["build"]
            entry_dir = Path(scratch) / "loader-entry-v1"
            entry_dir.mkdir()
            results["loader-entry-v1"] = entry_build(entry_dir, first_stage)
        receipts = {name: check_profile(name, built, expected[name]) for name, built in results.items()}
        if args.output:
            args.output.mkdir()
            for name, built in results.items():
                write_profile(args.output / name, built)
    print(json.dumps(receipts, indent=2))


if __name__ == "__main__":
    main()
