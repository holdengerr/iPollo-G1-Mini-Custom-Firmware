"""Small source-only test of known stale reply retirement in the journal."""

from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

from build import compile_ledger


EPOCH = "1" * 32
IMAGE = "a" * 64
BOOT = "b" * 64
JOB = "c" * 64
WORK = "d" * 64
PROOF = "e" * 64


def run(binary, root, *args, success=True):
    completed = subprocess.run(
        [str(binary), str(root), *args],
        capture_output=True,
        text=True,
        timeout=10,
    )
    if success:
        assert completed.returncode == 0, (args, completed.stderr)
    else:
        assert completed.returncode != 0, (args, completed.stdout, completed.stderr)
    return completed.stdout.strip()


def digest_files(root):
    return {
        path.name: sha256(path.read_bytes()).hexdigest()
        for path in root.iterdir() if path.is_file()
    }


with tempfile.TemporaryDirectory(prefix="g1-known-stale-") as temp:
    base = Path(temp)
    binary = compile_ledger(base / "epoch-segmented-observe.host")
    journal = base / "journal"
    journal.mkdir(mode=0o700)
    assert run(binary, journal, "provision", "0" * 32, IMAGE, BOOT, "1") == "ok"
    assert run(binary, journal, "begin", EPOCH, IMAGE, BOOT, "2") == "ok"
    assert run(binary, journal, "reserve", EPOCH, "1", "2",
               "exact-verified", JOB, WORK, PROOF) == "submit_id=1000"
    assert "pending=1" in run(binary, journal, "status")
    assert run(binary, journal, "reply", EPOCH, "1000", "stale-32503") == "ok"
    status = run(binary, journal, "status")
    assert "next=1001 pending=0 records=4" in status, status
    before = digest_files(journal)
    for args in (
        ("reply", EPOCH, "1000", "stale-32503"),
        ("reply", EPOCH, "9999", "stale-32503"),
        ("reply", EPOCH, "1000", "unknown-error"),
    ):
        run(binary, journal, *args, success=False)
        assert digest_files(journal) == before, args
    assert run(binary, journal, "observe", EPOCH, "2", "4dc10002") == "ok"
    assert "arm_observed=2" in run(binary, journal, "status")

print("KNOWN_STALE_LEDGER_TEST_PASS native")
