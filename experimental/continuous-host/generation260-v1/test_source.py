from hashlib import sha256
from pathlib import Path


ROOT = Path(__file__).resolve().parent
EXPECTED = {
    "custom_mcu_host_generation260_v4.lua": "3d1e24c638c38029bf3971a82ee81fcd2862a850e388bcece1bfd85e51046408",
    "HOST_V4_DIFF.txt": "2beb9eea212c6b51fffe6f4f30a99d3b638bcc2f82dade169e6f124ea5b6c8d1",
}
ALLOWED = set(EXPECTED) | {"README.md", "SOURCE_SHA256SUMS", "test_source.py"}


def main() -> None:
    actual = {p.name for p in ROOT.iterdir() if p.is_file()}
    assert actual == ALLOWED, (actual - ALLOWED, ALLOWED - actual)
    for name, digest in EXPECTED.items():
        data = (ROOT / name).read_bytes()
        if name == "HOST_V4_DIFF.txt":
            data = data.replace(b"\r\n", b"\n")
        assert sha256(data).hexdigest() == digest, name
    lines = (ROOT / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()
    assert lines == [f"{digest}  {name}" for name, digest in EXPECTED.items()]
    print("PASS exact source bytes and five-file public allowlist")


if __name__ == "__main__":
    main()
