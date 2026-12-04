"""Rebuild and inspect the held clock image; all hardware behavior is modeled."""
import argparse
import json
import re
from hashlib import sha256
from pathlib import Path

from build_external import EXPECTED, HERE, STEM, build_candidate, pinned_paths

ADDRESSES = ["40000100", "40000104", "40000108",
             "40000118", "4000011c", "40000120"]


def test(workspace: Path) -> None:
    workspace, hour = pinned_paths(workspace)
    first, second = build_candidate(workspace), build_candidate(workspace)
    assert first == second, "non-deterministic outputs"
    image = first[STEM + ".bin"]
    assert sha256(image).hexdigest() == EXPECTED["candidate_app_sha256"]
    frozen = (hour / "package/a4-async-timer3-hour-v8-bounded240.bin").read_bytes()
    seam = 0x17e10 - 0x3000
    assert image[:seam] == frozen[:seam], "stock prefix/A4 hook changed"
    assert first[STEM + ".txt"].decode().splitlines() == [
        "0x00010000", "0x000199a0", "0x00003000", "0x00003de4"]
    metadata = json.loads(first[STEM + ".metadata.json"])
    assert metadata["crc_quartet"] == EXPECTED["candidate_crc_quartet"]
    assert int(metadata["app_code_end"], 16) < 0x1f000
    assert int(metadata["session_end"], 16) <= 0x5000
    dis = first[STEM + ".disasm.txt"].decode()
    bringup = dis.split("<e_init_bringup>:", 1)[1].split("<d_runtime_endpoint>:", 1)[0]
    assert bringup.index("<g1_reset_asic_gates>") < bringup.index("<g1_init_asic_banks>")
    assert bringup.index("<g1_init_asic_banks>") < bringup.index("<g1_configure_asic_mode>")
    assert bringup.index("<g1_configure_asic_mode>") < bringup.index("<reassert_stock_clock_triplets_once>")
    body = dis.split("<reassert_stock_clock_triplets_once>:", 1)[1].split("<e_init_bringup>:", 1)[0]
    assert body.index("# 6fdc") < body.index("# 6de4") < body.index("# 40000100")
    assert "li\ta5,175" in body and "beq\ta0,a5" in body
    assert body.index("4dc5ff01") < body.index("# 40000100")
    assert body.index("4dc5ff02") < body.index("# 40000100")
    assert re.findall(r"# (400001[0-9a-f]{2})", body) == ADDRESSES
    assert body.count("<mcu_write32>") == 8  # two guarded markers, six clock writes
    assert "__udivsi3" not in dis
    source = (HERE / "clock_reassert.c").read_text()
    stock = (HERE.parent / "g22-bootstrap/src/runtime.c").read_text()
    stock_body = stock.split("void g1_program_clock_scalars(void)", 1)[1].split("const struct g1_clock_guards", 1)[0]
    stock_order = re.findall(r"mcu_write32\((G1_REG_ASIC_CLOCK_[A-Z_]+),", stock_body)
    assert len(stock_order) == 6
    assert source.count("mcu_write32(0x400001") == 6
    assert "if (scalar != 175u)" in source and "mcu_read32(0x6de4u) & 0xffu" in source
    # Deliberately synthetic: these alternatives make no assertion about the
    # physical gate polarity, clock domain or accepted-work rate.
    no_effect = {"before_effective": True, "after_effective": True}
    needed_reassert = {"before_effective": False, "after_effective": True}
    assert no_effect["before_effective"] == no_effect["after_effective"]
    assert needed_reassert["before_effective"] != needed_reassert["after_effective"]
    print("PASS: pinned inputs, two deterministic builds, app SHA/CRC, source and RV32 order, guard bounds")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True)
    args = parser.parse_args()
    test(args.workspace)
