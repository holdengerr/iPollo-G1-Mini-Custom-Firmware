"""Rebuild pinned continuation host from external frozen hour source and review patch."""
import argparse
import difflib
from hashlib import sha256
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
OBS = HERE.parent / "hour-prior-cmd04-observe-v1"
OBS_SOURCE = OBS / "custom_mcu_host_prior_cmd04_observe_v1.lua"
CANDIDATE = HERE / "custom_mcu_host_prior_cmd04_continue_v1.lua"
PATCH = HERE / "continuation.patch"
BASE_SHA = "b9ed7d5d70c0ba2653e841cc0382ecd8cda1c2ce8e16825fffc96df883f0ecf8"
CANDIDATE_SHA = "182c26a471508327940fad13a512e44687c3ca30b3055740ce50c74f8d89c3da"


def generate_patch():
    old = OBS_SOURCE.read_bytes().replace(b"\r\n", b"\n")
    new = CANDIDATE.read_bytes().replace(b"\r\n", b"\n")
    assert sha256(old).hexdigest() == "b4210e03bf42083f2fea586c6b4d70e35e975df80eac9911fbe1e9d01f89ab54"
    patch = "".join(difflib.unified_diff(
        old.decode().splitlines(keepends=True), new.decode().splitlines(keepends=True),
        fromfile="a/host.lua", tofile="b/host.lua", n=3))
    PATCH.write_text(patch, encoding="utf-8", newline="\n")
    print("candidate_sha256=" + sha256(new).hexdigest())


def build(base):
    assert sha256(base).hexdigest() == BASE_SHA, "external frozen host SHA mismatch"
    observed = runpy.run_path(str(OBS / "build_candidate.py"))["build"](base)
    assert observed == OBS_SOURCE.read_bytes().replace(b"\r\n", b"\n")
    with tempfile.TemporaryDirectory(prefix="g1-prior-continue-") as folder:
        host = Path(folder) / "host.lua"
        host.write_bytes(observed)
        patch_file = Path(folder) / "review.patch"
        patch_file.write_bytes(PATCH.read_bytes().replace(b"\r\n", b"\n"))
        applied = subprocess.run(["git", "apply", "--unsafe-paths", "--whitespace=nowarn", str(patch_file)],
                                 cwd=folder, capture_output=True, text=True)
        if applied.returncode: raise RuntimeError("review patch failed: " + applied.stderr)
        candidate = host.read_bytes().replace(b"\r\n", b"\n")
    assert sha256(candidate).hexdigest() == CANDIDATE_SHA, "candidate SHA mismatch"
    assert candidate == CANDIDATE.read_bytes().replace(b"\r\n", b"\n"), "checked-in source differs"
    return candidate


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--generate-patch", action="store_true")
    args = parser.parse_args()
    if args.generate_patch:
        generate_patch()
    else:
        if args.base is None: parser.error("--base required")
        result = build(args.base.read_bytes())
        if args.output: args.output.write_bytes(result)
        print("candidate_sha256=" + sha256(result).hexdigest())
