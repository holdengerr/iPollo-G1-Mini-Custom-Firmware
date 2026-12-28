"""Rebuild the guarded clock image against hash-pinned external frozen inputs.

No vendor image, loader, or generated binary is stored in this repository.
"""
from __future__ import annotations

import argparse
import importlib.util
import inspect
import json
import tempfile
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
STEM = "a4-async-timer3-hour-v9-clock-reassert-once"
EXPECTED = json.loads((HERE / "expected.json").read_text(encoding="ascii"))


def digest(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()


def pinned_paths(workspace: Path) -> tuple[Path, Path]:
    workspace = workspace.resolve(strict=True)
    hour = workspace / "outputs/custom-pipeline-overnight/mcu/async_timer3_hour_v8"
    checks = (
        (hour / "build.py", "external_hour_builder_sha256"),
        (hour.parent / "continuous_init_support.c", "external_hour_init_source_sha256"),
        (hour / "package/a4-async-timer3-hour-v8-bounded240.bin", "external_hour_app_sha256"),
        (workspace / "firmware/Mini-G22-Loader.bin", "external_stock_loader_sha256"),
        (HERE / "clock_reassert.c", "source_sha256"),
    )
    for path, key in checks:
        if digest(path) != EXPECTED[key]:
            raise ValueError(f"input hash mismatch: {path}")
    return workspace, hour


def build_candidate(workspace: Path) -> dict[str, bytes]:
    _, hour = pinned_paths(workspace)
    spec = importlib.util.spec_from_file_location("frozen_hour_builder", hour / "build.py")
    assert spec and spec.loader
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    source = inspect.getsource(module.build)
    anchor = 'PARENT / "continuous_init_support.c"'
    if source.count(anchor) != 1:
        raise ValueError("frozen hour source-list anchor changed")
    context = vars(module).copy()
    context["STEM"] = STEM
    context["VARIANT_SUPPORT"] = HERE / "clock_reassert.c"
    exec(source.replace(anchor, "VARIANT_SUPPORT"), context)
    with tempfile.TemporaryDirectory(prefix="g1-clock-reassert-") as scratch:
        outputs = context["build"](Path(scratch))
    metadata = json.loads(outputs[STEM + ".metadata.json"])
    metadata["clock_reassert_profile"] = "guarded_once_after_custom_a4_mode"
    outputs[STEM + ".metadata.json"] = (json.dumps(metadata, indent=2) + "\n").encode()
    if sha256(outputs[STEM + ".bin"]).hexdigest() != EXPECTED["candidate_app_sha256"]:
        raise ValueError("candidate app differs from reviewed hash")
    if metadata["crc_quartet"] != EXPECTED["candidate_crc_quartet"]:
        raise ValueError("candidate CRC quartet differs")
    if metadata["app_code_end"] != EXPECTED["candidate_code_end"] or \
            metadata["session_end"] != EXPECTED["candidate_session_end"]:
        raise ValueError("candidate code/session bounds differ")
    return outputs


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True,
                        help="authorized evidence workspace with pinned hour inputs")
    parser.add_argument("--output", type=Path, help="optional output directory outside checkout")
    args = parser.parse_args()
    first, second = build_candidate(args.workspace), build_candidate(args.workspace)
    if first != second:
        raise ValueError("two independent builds differ")
    if args.output:
        target = args.output.resolve()
        repository = HERE.parents[1]
        if target == repository or repository in target.parents:
            raise ValueError("generated artifacts must stay outside source checkout")
        target.mkdir(parents=True, exist_ok=False)
        for name, content in first.items():
            (target / name).write_bytes(content)
        (target / "SHA256SUMS").write_text("".join(
            f"{sha256(content).hexdigest()}  {name}\n" for name, content in sorted(first.items())),
            encoding="ascii")
    print(json.dumps({"result": "reproduced", "app_sha256": EXPECTED["candidate_app_sha256"],
                      "crc_quartet": EXPECTED["candidate_crc_quartet"],
                      "code_end": EXPECTED["candidate_code_end"],
                      "session_end": EXPECTED["candidate_session_end"]}, indent=2))


if __name__ == "__main__":
    main()
