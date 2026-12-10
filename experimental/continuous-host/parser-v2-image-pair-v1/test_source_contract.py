"""Exact PR24 host pin successor; source-only and no hardware access."""
from hashlib import sha256
from pathlib import Path
import difflib

HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "stale-reply-aggregate-cap-v1" / "custom_mcu_host_stale_cap_v1.lua"
CHILD = HERE / "custom_mcu_host_parser_v2.lua"
PARENT_SHA = "31006aa3bfb772522ab768c9502029856d4e0296832b14bab2c5f2c1f1cf86dd"
CHILD_SHA = "6824c5a972657306dd73b5f08230ca021cbbcd4c9983366e90fb6b9b9b4e5f66"
OLD_IMAGE = b"89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840"
NEW_IMAGE = b"b8ba7b2aadcd0acca46625489dd10f2c3afb6cb7cef68cebda31730786c206ff"

def digest(path: Path) -> str:
    return sha256(path.read_bytes()).hexdigest()

def main() -> None:
    assert digest(PARENT) == PARENT_SHA
    assert digest(CHILD) == CHILD_SHA
    parent = PARENT.read_bytes()
    child = CHILD.read_bytes()
    assert parent.count(OLD_IMAGE) == 1
    assert child == parent.replace(OLD_IMAGE, NEW_IMAGE)
    assert OLD_IMAGE not in child and child.count(NEW_IMAGE) == 1
    diff = "".join(difflib.unified_diff(
        PARENT.read_text(encoding="utf-8").splitlines(keepends=True),
        CHILD.read_text(encoding="utf-8").splitlines(keepends=True),
        fromfile="PR24-host", tofile="host-paired-to-reviewed-MCU-v2"))
    assert (HERE / "SOURCE_DIFF.txt").read_text(encoding="utf-8") == diff
    assert diff.count("-         image_sha==") == 1
    assert diff.count("+         image_sha==") == 1
    rows = (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(rows) == 5
    for row in rows:
        expected, name = row.split("  ", 1)
        assert digest(HERE / name) == expected, name
    assert {p.name for p in HERE.iterdir() if p.is_file()} == {
        ".gitattributes", "README.md", "SOURCE_DIFF.txt", "SOURCE_SHA256SUMS",
        "custom_mcu_host_parser_v2.lua", "test_source_contract.py"}
    print("PASS exact PR24 one-line SHA pairing, all source hashes, source-only allowlist")

if __name__ == "__main__":
    main()
