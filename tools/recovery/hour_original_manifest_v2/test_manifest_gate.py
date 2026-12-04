"""Offline Stage B manifest-pin regression; never invokes the recovery controller."""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "recover_hour_original_v2.sh"
FIXTURE = HERE / "STAGE_B_SHA256SUMS.fixture"
OLD_PIN = "b7de56bb94ef2316a42af843f65dc14edf709ea05433efe2b639190b9606740968"
VERIFIED_PIN = "b7de56bb94ef2316a42cd636c44d7242af614fe7a4747f741f10e781ae01f0d1"
PREDICATE = 'actual=$(sha256sum "$1") && [ "${actual%% *}" = "$2" ]'


def target_path(path: Path) -> str:
    if os.name != "nt":
        return str(path)
    result = subprocess.run(["wsl.exe", "--exec", "wslpath", "-a", "-u", str(path)],
                            check=True, capture_output=True, text=True)
    return result.stdout.strip()


def gate(path: Path, pin: str) -> bool:
    prefix = ["wsl.exe", "--exec"] if os.name == "nt" else []
    result = subprocess.run(prefix + ["sh", "-c", PREDICATE, "manifest-gate",
                                      target_path(path), pin], capture_output=True)
    return result.returncode == 0


def main() -> None:
    source = SCRIPT.read_text(encoding="ascii")
    embedded = re.findall(r'^pin "\$B/SHA256SUMS" ([0-9a-f]+) &&$', source, re.M)
    assert embedded == [VERIFIED_PIN]
    assert OLD_PIN not in source
    manifest = FIXTURE.read_bytes()
    assert hashlib.sha256(manifest).hexdigest() == VERIFIED_PIN
    entries = manifest.decode("ascii").splitlines()
    assert len(entries) == 10
    assert all(re.fullmatch(r"[0-9a-f]{64}  (?:candidate|original|tools)/[^/]+", e)
               for e in entries)
    with tempfile.TemporaryDirectory(prefix="g1-hour-manifest-") as temp:
        path = Path(temp) / "SHA256SUMS"
        path.write_bytes(manifest)
        assert not gate(path, OLD_PIN), "old 66-character pin must reject"
        assert gate(path, VERIFIED_PIN), "corrected pin must admit"
        path.write_bytes(manifest + b"\n")
        assert not gate(path, VERIFIED_PIN), "altered manifest must reject"
    print("PASS: verified Stage B manifest, old refusal, V2 admission, altered refusal")
    print("PASS: no loader, controller, service, or hardware access")


if __name__ == "__main__":
    main()
