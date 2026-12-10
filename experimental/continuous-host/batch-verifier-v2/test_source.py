"""Offline source/allowlist check. Does not open a device or require proof data."""
from __future__ import annotations

import difflib
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "generation260-v1/custom_mcu_host_generation260_v4.lua"
HOST = HERE / "custom_mcu_host_generation260_batch_v2.lua"
ALLOW = {
    ".gitattributes", "README.md", "SOURCE_SHA256SUMS", "build.py", "test_source.py", "test_native.py",
    "HOST_DIFF.txt", "custom_mcu_host_generation260_batch_v2.lua",
    "batch_proof_gate.c", "bounded_batch_exec.c", "proof_gate.c",
    "proof_math.c", "stage_d_host_math.h",
}
assert {p.name for p in HERE.iterdir() if p.is_file()} == ALLOW
assert not any(p.is_dir() for p in HERE.iterdir())
assert sha256(PARENT.read_bytes()).hexdigest() == "3d1e24c638c38029bf3971a82ee81fcd2862a850e388bcece1bfd85e51046408"
assert sha256(HOST.read_bytes()).hexdigest() == "7593b82f4d9b050fc811109d300c6e3b1e060087a0d795528aa69a5571e37b0d"
source = HOST.read_text("ascii")
assert source.count("  local function validate_result(frame,w)") == 1
assert source.count("validate_result(frame,candidate)") == 1
assert source.count("  local function batch_validate_result(candidates,result_path,validation_begin)") == 1
assert source.count("batch_validate_result(candidates,result_path,validation_begin)") == 2
assert source.count("eb1e28842a8e583882d24b3a1a8c662cb5ea5971893549522b2c963f03581a40") == 1
assert source.count("65dc379ff39a4f18d5a60226439325358afb2ce0e3d9891f386b84add7a20469") == 1
assert "067d027399035175007b2d547f7c553a5fd310267731c7c3d643e821b2ca116e" not in source
original = PARENT.read_text("ascii")
diff = "".join(difflib.unified_diff(original.splitlines(True), source.splitlines(True),
    fromfile="generation260-v1/custom_mcu_host_generation260_v4.lua",
    tofile="batch-verifier-v2/custom_mcu_host_generation260_batch_v2.lua"))
assert (HERE / "HOST_DIFF.txt").read_bytes() == diff.encode("ascii")
lines = (HERE / "SOURCE_SHA256SUMS").read_text("ascii").splitlines()
assert len(lines) == len(ALLOW) - 1
seen: set[str] = set()
for line in lines:
    digest, name = line.split("  ", 1)
    assert name in ALLOW - {"SOURCE_SHA256SUMS"} and name not in seen
    assert sha256((HERE / name).read_bytes()).hexdigest() == digest
    seen.add(name)
assert seen == ALLOW - {"SOURCE_SHA256SUMS"}
print("BATCH_SOURCE_EXPORT_PASS")
