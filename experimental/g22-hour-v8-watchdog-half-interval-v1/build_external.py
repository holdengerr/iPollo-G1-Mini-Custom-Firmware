"""Reproduce the held watchdog half-interval build from pinned external evidence."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import tempfile

HERE = Path(__file__).resolve().parent
HOUR_PATH = Path("outputs/custom-pipeline-overnight/mcu/async_timer3_hour_v8")
BASE_STEM = "a4-async-timer3-hour-v8-bounded240"
STEM = "a4-async-hour-v8-watchdog-half-interval-v1"
EXPECTED = json.loads((HERE / "expected.json").read_text(encoding="ascii"))
BASE_INTERVAL, INTERVAL = 0x20000, 0x10000
COMPARE_PC = 0x181F8
BASE_MACRO = b"#define PROGRESS_SAMPLE_INTERVAL UINT32_C(0x20000)"
NEW_MACRO = b"#define PROGRESS_SAMPLE_INTERVAL UINT32_C(0x10000)"
UNITS = ("async_runtime.c", "async_core.c", "async_core.h", "async_entry.S", "async.ld")


def pinned(path, digest):
    data = path.read_bytes()
    if sha256(data).hexdigest() != digest:
        raise ValueError(f"input hash mismatch: {path}")
    return data


def build_in(hour, area):
    source = area / "source"
    source.mkdir()
    for name in UNITS:
        data = (hour / name).read_bytes()
        if name == "async_runtime.c":
            if data.count(BASE_MACRO) != 1:
                raise ValueError("frozen source must contain exactly one cadence anchor")
            data = data.replace(BASE_MACRO, NEW_MACRO)
        (source / name).write_bytes(data)
    frozen_builder = runpy.run_path(str(hour / "build.py"))["build"]
    frozen_builder.__globals__.update(HERE=source, STEM=STEM)
    outputs = frozen_builder(area)
    baseline = (hour / "package" / (BASE_STEM + ".bin")).read_bytes()
    expected_image = bytearray(baseline)
    offset = COMPARE_PC - 0x3000
    if struct.unpack_from("<I", expected_image, offset)[0] != 0x00020737:
        raise ValueError("frozen compare opcode changed")
    struct.pack_into("<I", expected_image, offset, 0x00010737)
    if outputs[STEM + ".bin"] != expected_image:
        raise ValueError("image differs from frozen hour-v8 outside the expected threshold immediate")
    if outputs[STEM + ".txt"] != (hour / "package" / (BASE_STEM + ".txt")).read_bytes():
        raise ValueError("loader sidecar changed")
    meta_name = STEM + ".metadata.json"
    meta = json.loads(outputs[meta_name])
    meta.update(progress_sample_interval_ready_low_turns=INTERVAL,
                original_sample_interval_ready_low_turns=BASE_INTERVAL,
                changed_pc=hex(COMPARE_PC),
                baseline_app_sha256=sha256(baseline).hexdigest(),
                sole_image_delta="00020737 -> 00010737", physical_clock_measured=False)
    outputs[meta_name] = (json.dumps(meta, indent=2) + "\n").encode()
    digests = {name: sha256(content).hexdigest() for name, content in outputs.items()}
    if digests != EXPECTED["output_sha256"]:
        mismatches = sorted(name for name in digests.keys() | EXPECTED["output_sha256"].keys()
                            if digests.get(name) != EXPECTED["output_sha256"].get(name))
        raise ValueError(f"artifact pin mismatch: {mismatches}")
    if meta["crc_quartet"] != EXPECTED["crc_quartet"]:
        raise ValueError("CRC quartet changed")
    return outputs


def reproduce(workspace):
    workspace = workspace.resolve(strict=True)
    for path, digest in EXPECTED["external_sha256"].items():
        pinned(workspace / path, digest)
    hour = workspace / HOUR_PATH
    with tempfile.TemporaryDirectory(prefix="g22-half-watchdog-") as first, \
         tempfile.TemporaryDirectory(prefix="g22-half-watchdog-") as second:
        one, two = build_in(hour, Path(first)), build_in(hour, Path(second))
    if one != two:
        raise ValueError("independent build outputs differ")
    return one


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", required=True, type=Path, help="authorized hour-v8 evidence workspace")
    parser.add_argument("--output", type=Path, help="optional new output directory outside the checkout")
    args = parser.parse_args()
    outputs = reproduce(args.workspace)
    if args.output is not None:
        output = args.output.resolve()
        checkout = HERE.parents[1]
        if output == checkout or checkout in output.parents:
            parser.error("generated artifacts must stay outside this source checkout")
        output.mkdir(parents=True, exist_ok=False)
        for name, data in outputs.items():
            (output / name).write_bytes(data)
        manifest = "".join(f"{sha256(content).hexdigest()}  {name}\n" for name, content in sorted(outputs.items()))
        (output / "SHA256SUMS").write_bytes(manifest.encode("ascii"))
    print(json.dumps({"app_sha256": EXPECTED["output_sha256"][STEM + ".bin"],
                      "crc_quartet": EXPECTED["crc_quartet"], "builds_matched": 2}, indent=2))


if __name__ == "__main__":
    main()
