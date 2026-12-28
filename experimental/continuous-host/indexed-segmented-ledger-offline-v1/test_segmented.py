"""Native, local-only segmented ledger boundary and corruption tests."""

from pathlib import Path
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
E = "a" * 32
IMAGE = "b" * 64
BOOT = "c" * 64
WORK = "d" * 64
RESULT = "e" * 64


def call(binary, root, *args, ok=True):
    p = subprocess.run([str(binary), str(root), *map(str, args)],
                       text=True, capture_output=True)
    if ok:
        assert p.returncode == 0, (args, p.stdout, p.stderr)
    else:
        assert p.returncode == 2 and p.stderr.startswith("HOLD:"), (
            args, p.returncode, p.stdout, p.stderr)
    return p.stdout.strip()


def reserve(binary, root, gen, pool, sig, ok=True):
    return call(binary, root, "reserve", E, gen, pool, "exact-verified",
                WORK, RESULT, sig, ok=ok)


def main():
    with tempfile.TemporaryDirectory(prefix="g22-segmented-") as temp:
        area = Path(temp)
        binary = area / "ledger"
        subprocess.run(["gcc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                        "-DLEDGER_MAX_RECORDS=4", "-DLEDGER_MAX_TOTAL_RECORDS=16",
                        str(HERE / "epoch_segmented_index.c"), str(HERE / "sha256.c"),
                        "-o", str(binary)], check=True)
        root = area / "root"
        root.mkdir(mode=0o700)
        assert call(binary, root, "provision", E, IMAGE, BOOT, 1) == "ok"
        assert reserve(binary, root, 1, 1, "1" * 64) == "submit_id=1000"
        assert "pending=1" in call(binary, root, "status")
        reserve(binary, root, 2, 1, "2" * 64, ok=False)
        assert call(binary, root, "reply", E, 1000, "ok-null") == "ok"
        assert call(binary, root, "pool", E, 2) == "ok"  # 4 records in segment 0.
        assert reserve(binary, root, 2, 2, "2" * 64) == "submit_id=1001"
        assert "segments=2" in call(binary, root, "status")
        reserve(binary, root, 3, 2, "1" * 64, ok=False)  # Prior segment duplicate.
        call(binary, root, "reply", E, 1001, "false-null")
        call(binary, root, "pool", E, 3)
        assert reserve(binary, root, 3, 3, "3" * 64) == "submit_id=1002"
        assert "pending=1" in call(binary, root, "status")
        call(binary, root, "reply", E, 1002, "ok-null")  # Segment 2 begins.
        status = call(binary, root, "status")
        assert "next=1003" in status and "segments=3" in status and "pending=0" in status
        epoch_clone = area / "epoch-continuation"
        shutil.copytree(root, epoch_clone)
        newer = "f" * 32
        call(binary, epoch_clone, "begin", newer, IMAGE, BOOT, 4)
        reserve(binary, epoch_clone, 4, 4, "4" * 64, ok=False)  # Old actor.
        call(binary, epoch_clone, "reserve", newer, 4, 4, "exact-verified",
             WORK, RESULT, "1" * 64, ok=False)  # Prior epoch signature.
        assert call(binary, epoch_clone, "reserve", newer, 4, 4, "exact-verified",
                    WORK, RESULT, "4" * 64) == "submit_id=1003"
        # Exhaust the global four-segment cap without resetting IDs or state.
        for pe in range(4, 11):
            call(binary, root, "pool", E, pe)
        assert "records=16" in call(binary, root, "status")
        call(binary, root, "pool", E, 11, ok=False)
        assert "records=16" in call(binary, root, "status")
        for name in ("segment.000001", "segment.000002", "HEAD"):
            clone = area / ("missing-" + name.replace(".", "-"))
            shutil.copytree(root, clone)
            (clone / name).unlink()
            call(binary, clone, "status", ok=False)
        corrupt = area / "corrupt"
        shutil.copytree(root, corrupt)
        p = corrupt / "segment.000000"
        data = bytearray(p.read_bytes()); data[70] ^= 1; p.write_bytes(data)
        call(binary, corrupt, "status", ok=False)
        ambiguous = area / "ambiguous-head"
        shutil.copytree(root, ambiguous)
        hp = ambiguous / "HEAD"
        hp.write_text(hp.read_text().replace("G22SEG1|3|", "G22SEG1|03|"))
        call(binary, ambiguous, "status", ok=False)
        for name, payload in (("extra", b""), ("head-temp", b"partial")):
            clone = area / name
            shutil.copytree(root, clone)
            (clone / ("segment.000004" if name == "extra" else "HEAD.tmp")).write_bytes(payload)
            call(binary, clone, "status", ok=False)
        torn = area / "torn"
        shutil.copytree(root, torn)
        with (torn / "segment.000003").open("ab") as out:
            out.write(b"\x00\x00")
        call(binary, torn, "status", ok=False)
        # Fsync-before-head crash: a complete extra record cannot be adopted.
        uncommitted = area / "uncommitted"
        shutil.copytree(root, uncommitted)
        first = (root / "segment.000000").read_bytes()
        size = int.from_bytes(first[:4], "big")
        with (uncommitted / "segment.000003").open("ab") as out:
            out.write(first[:68 + size])
        call(binary, uncommitted, "status", ok=False)
        orphan = area / "orphan"
        orphan.mkdir(mode=0o700)
        (orphan / "root.lock").write_bytes(b"")
        call(binary, orphan, "provision", E, IMAGE, BOOT, 1, ok=False)
        print("SEGMENTED_LEDGER_PASS four segments, global cap/IDs/duplicates, pending hold, crash/corruption gates")


if __name__ == "__main__":
    main()
