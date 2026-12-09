"""Self-contained source identity and publication-scope check."""
from __future__ import annotations

from hashlib import sha256
from pathlib import Path
import difflib
import re

HERE = Path(__file__).resolve().parent
BASE = HERE / "custom_mcu_host_rail_pair_v2.lua"
CANDIDATE = HERE / "custom_mcu_host_pool_reply_integrity_v1.lua"
EXPECTED = {
    BASE.name: "c292753936186f76ce84e66dda33888c8ba9c68bee3a9a7ed3b8737acc21b1c3",
    CANDIDATE.name: "856d84f6f943c3f572f0c04e740af1238790252fc6672012f2e9f9c482cdbc2a",
}
OLD = b'          local accepted=obj.result=="ok"\n'
NEW = (b'          local accepted=obj.result=="ok" and\n'
       b'                         (obj.error==nil or obj.error==json.null) and\n'
       b'                         obj.method==nil and obj.params==nil\n')
ALLOWED = {"custom_mcu_host_rail_pair_v2.lua", "custom_mcu_host_pool_reply_integrity_v1.lua",
           "README.md", "HOST_DIFF.txt", "test_source.py", "SOURCE_SHA256SUMS"}


def main() -> None:
    assert {p.name for p in HERE.iterdir()} == ALLOWED, "unexpected file in public package"
    original, candidate = BASE.read_bytes(), CANDIDATE.read_bytes()
    for path, data in ((BASE, original), (CANDIDATE, candidate)):
        assert sha256(data).hexdigest() == EXPECTED[path.name], path.name
    assert original.count(OLD) == 1
    assert candidate == original.replace(OLD, NEW), "unexpected host behavior change"
    diff = "".join(difflib.unified_diff(original.decode().splitlines(True),
                                        candidate.decode().splitlines(True),
                                        fromfile="pinned rail host",
                                        tofile="pool reply integrity v1"))
    assert (HERE / "HOST_DIFF.txt").read_text(encoding="utf-8") == diff
    for path in (BASE, CANDIDATE, HERE / "HOST_DIFF.txt", HERE / "README.md"):
        data = path.read_bytes()
        for forbidden in (b"BEGIN PRIVATE KEY", b"BEGIN OPENSSH PRIVATE KEY",
                          b"192.168.", b"root@", b"stratum+tcp://"):
            assert forbidden not in data, (path.name, forbidden)
        assert not re.search(rb"[A-Za-z]:\\\\(?:Users|G1MiniReverse)", data), path.name
    rows = (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert len(rows) == len(ALLOWED) - 1
    assert {row.split("  ", 1)[1] for row in rows} == ALLOWED - {"SOURCE_SHA256SUMS"}
    for row in rows:
        wanted, name = row.split("  ", 1)
        # Git may check out text=auto members with CRLF on Windows. The two
        # executable Lua sources were already checked byte for byte above.
        canonical = (HERE / name).read_bytes().replace(b"\r\n", b"\n")
        assert sha256(canonical).hexdigest() == wanted, name
    print("PASS exact source delta, six-file publication allowlist, no raw/private artifacts")


if __name__ == "__main__":
    main()
