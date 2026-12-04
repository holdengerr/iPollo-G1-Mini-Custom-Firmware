"""Reproduce the held retry image using the hash-pinned external archive."""

import argparse
import difflib
from hashlib import sha256
import json
from pathlib import Path
import re
import runpy
import tempfile

HERE = Path(__file__).resolve().parent
HOUR_PATH = Path("outputs/custom-pipeline-overnight/mcu/async_timer3_hour_v8")
BASE_STEM = "a4-async-timer3-hour-v8-bounded240"
EXPECTED = json.loads((HERE / "expected.json").read_text(encoding="ascii"))
UNITS = ("async_runtime.c", "async_core.c", "async_core.h", "async_entry.S", "async.ld")
STEM = "a4-async-hour-v8-result-retry-v1"
SESSION_FIELDS = b"""    bool watchdog_limit;
    uint32_t retry_wait_turns;
    uint16_t retry_timer_anchor;
    bool retry_sent;
    uint8_t retained_result[ASYNC_RESULT_BYTES];
"""
ORIGINAL_SEND = b"""static bool send_result(void *context, const uint8_t frame[ASYNC_RESULT_BYTES])
{
    (void)context;
    return send_bytes(frame, ASYNC_RESULT_BYTES);
}"""
LAST_LOOP_STEP = b"""        if (!timer3_step(&state)) {
            if (state.core.generation != 0) gate_clocks();
            for (;;) __asm__ volatile("" : : : "memory");
        }"""
RETRY_SERVICE = b"""
        const enum result_retry_status retry = retry_pending(&state);
        if (retry != RESULT_RETRY_WAIT) stop_retry(&state, retry);"""


def pinned(path, digest):
    content = path.read_bytes()
    if sha256(content).hexdigest() != digest:
        raise ValueError(f"external or source input hash mismatch: {path}")
    return content


def replace(content, anchor, replacement):
    if content.count(anchor) != 1:
        raise ValueError(f"expected one frozen source anchor: {anchor!r}")
    return content.replace(anchor, replacement)


def build(base, area):
    source = area / "source"
    source.mkdir()
    original = variant = None
    retry_source = pinned(HERE / "result_retry.inc", EXPECTED["retry_source_sha256"])
    for name in UNITS:
        data = (base / name).read_bytes()
        if name == "async_runtime.c":
            original = data
            data = replace(data, b"    bool watchdog_limit;\n", SESSION_FIELDS)
            data = replace(data, ORIGINAL_SEND, retry_source.rstrip(b"\n"))
            data = replace(data, LAST_LOOP_STEP, LAST_LOOP_STEP + RETRY_SERVICE)
            variant = data
        (source / name).write_bytes(data)
    compiler = runpy.run_path(str(base / "build.py"))["build"]
    compiler.__globals__.update(HERE=source, STEM=STEM)
    files = compiler(area)
    old = (base / "package" / f"{BASE_STEM}.bin").read_bytes()
    image = files[STEM + ".bin"]
    assert image[:0x17e10 - 0x3000] == old[:0x17e10 - 0x3000]
    original_text = original.decode().splitlines(keepends=True)
    variant_text = variant.decode().splitlines(keepends=True)
    files["runtime-source.diff"] = "".join(difflib.unified_diff(
        original_text, variant_text, fromfile="frozen/async_runtime.c", tofile="retry/async_runtime.c")).encode()
    metadata_name = STEM + ".metadata.json"
    metadata = json.loads(files[metadata_name])
    assert metadata["progress_sample_interval_ready_low_turns"] == 0x20000
    if metadata["crc_quartet"] != EXPECTED["crc_quartet"]:
        raise ValueError("frozen CRC quartet drift")
    disasm = files[STEM + ".disasm.txt"].decode()
    symbols = {name.split(".")[0]: int(pc, 16) for pc, name in re.findall(r"(?m)^([0-9a-f]+) <([^>]+)>:", disasm)}
    required = ("send_bytes", "send_result", "retry_pending", "stop_retry", "collect", "async_init",
                "async_accept_work", "async_accept_ack", "async_poll_once", "seam_layout_entry_c")
    assert all(name in symbols for name in required), sorted(symbols)
    metadata.update(baseline_app_sha256=sha256(old).hexdigest(),
                    retry_limit=1, timer3_events_per_window=2, max_turns_per_window=0x40000,
                    retry_terminal_prefix="0x4def0000",
                    retry_symbols={name: hex(symbols[name]) for name in required})
    files[metadata_name] = (json.dumps(metadata, indent=2) + "\n").encode()
    stack = {}
    for usage in sorted(area.glob("*.su")):
        for line in usage.read_text().splitlines():
            match = re.fullmatch(r".+:([^\t:]+)\t(\d+)\t(static|dynamic(?:,bounded)?)", line)
            if match:
                stack[match[1].split(".")[0]] = {"bytes": int(match[2]), "bound": match[3]}
    assert all(name in stack for name in required), sorted(stack)
    files["stack-usage.json"] = (json.dumps(stack, indent=2, sort_keys=True) + "\n").encode()
    digests = {name: sha256(content).hexdigest() for name, content in files.items()}
    if digests != EXPECTED["output_sha256"]:
        expected = EXPECTED["output_sha256"]
        mismatches = sorted(name for name in digests.keys() | expected.keys()
                            if digests.get(name) != expected.get(name))
        raise ValueError(f"generated artifact pin mismatch: {mismatches}")
    return files


def reproduce(workspace):
    workspace = workspace.resolve(strict=True)
    for name, digest in EXPECTED["external_sha256"].items():
        pinned(workspace / name, digest)
    base = workspace / HOUR_PATH
    with tempfile.TemporaryDirectory(prefix="g22-result-retry-") as first, \
         tempfile.TemporaryDirectory(prefix="g22-result-retry-") as second:
        outputs = build(base, Path(first))
        if outputs != build(base, Path(second)):
            raise ValueError("deterministic rebuild drift")
    return outputs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True, help="authorized hour-v8 evidence workspace")
    parser.add_argument("--output", type=Path, help="optional new output directory outside the checkout")
    args = parser.parse_args()
    outputs = reproduce(args.workspace)
    if args.output is not None:
        target = args.output.resolve()
        repository = HERE.parents[1]
        if target == repository or repository in target.parents:
            parser.error("generated artifacts must stay outside this source checkout")
        target.mkdir(parents=True, exist_ok=False)
        for name, content in outputs.items():
            (target / name).write_bytes(content)
        manifest = "".join(f"{sha256(content).hexdigest()}  {name}\n" for name, content in sorted(outputs.items()))
        (target / "SHA256SUMS").write_bytes(manifest.encode("ascii"))
    print(outputs[STEM + ".metadata.json"].decode(), end="")


if __name__ == "__main__":
    main()
