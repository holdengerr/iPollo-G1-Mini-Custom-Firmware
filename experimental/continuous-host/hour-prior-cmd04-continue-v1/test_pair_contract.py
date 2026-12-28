"""Offline MCU/host protocol contract; no device access or proof-validity claim."""
from hashlib import sha256
import json
from pathlib import Path
import os
import runpy
import sys

ROOT = Path(os.environ["G1_PROJECT_ROOT"])
MCU = Path(os.environ.get("G1_MCU_RETRY_DIR", str(ROOT / "outputs/parallel-engineering/asic-engine/g22_hour_v8_result_retry_v1")))
sys.path.insert(0, str(MCU))
mod = runpy.run_path(str(MCU / "test_replay.py"))
model_path = ROOT / "g1m-custom-firmware/experimental/g22-hybrid-callbacks-v1/replay.py"
model = runpy.run_path(str(model_path))
package = MCU / "package"
metadata = json.loads(next(package.glob("*.metadata.json")).read_text())
image = next(package.glob("*.bin")).read_bytes()
assert sha256(image).hexdigest() == metadata["app_sha256"]
syms = mod["symbols"](next(package.glob("*.disasm.txt")).read_text())
f = mod["Fixture"](model, image, syms)
assert f.work_input(1)[0] == 1
original = f.proof()
assert f.work_input(2) == (0, b"")  # pending CMD00 refused in ACK_PENDING
f.retry(1, 0)
f.retry(2, 0, original)  # exact retained 186-byte resend
assert f.ack() == (1, b"")
assert f.ack() == (0, b"")  # second token is ignored in IDLE
assert f.work_input(2)[0] == 1
assert f.get(4) == 2
print(json.dumps({"modeled_only": True,
                  "mcu_image_sha256": metadata["app_sha256"],
                  "retry_byte_identical": f.cached() == original,
                  "old_work_rejected_before_ack": True,
                  "second_ack_ignored_before_new_work": True,
                  "new_work_admitted_after_ack": True}, indent=2))
