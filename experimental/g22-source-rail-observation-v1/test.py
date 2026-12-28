"""Focused RV32I fake-regulator trace, image pins and deterministic rebuild."""

from hashlib import sha256
from pathlib import Path
import json
import os
import subprocess
import sys

import build

ROOT = Path(__file__).resolve().parent
BOOT = ROOT.parent / "g22-bootstrap"
REVIEWED_IMAGE_SHA256 = "57cc5c47cee30dbdb70e4cfdba8efd76a26ac58baf0b7d76dee48f55d8aeb950"


def run(*args):
    p = subprocess.run([str(x) for x in args], capture_output=True, text=True, timeout=60)
    if p.returncode:
        raise AssertionError(f"exit {p.returncode}: {p.stderr or p.stdout}")
    return p.stdout


def linux_path(path):
    path = Path(path).resolve()
    if os.name == "nt":
        return "/mnt/" + path.drive[0].lower() + "/" + path.as_posix()[3:]
    return str(path)


def main():
    # Unchanged implementation and linker are consumed directly from the tracked source.
    for name in ("bootstrap.c", "regulator_bus.c", "target_io.c", "runtime.c"):
        assert name not in {p.name for p in ROOT.iterdir()}, name
        assert (BOOT / "src" / name).is_file(), name
    assert not (ROOT / "app.ld").exists()
    main_source = (ROOT / "boot_main.c").read_text()
    assert "if (state.regulator_family != 0xc0u)" in main_source
    assert "witness(0x6aff0003u)" in main_source
    assert "witness(g1_c0_page1_raw_word(&io))" in main_source
    assert "g1_init_asic_banks(" not in main_source
    assert "g1_reset_asic_gates(" not in main_source
    elf = ROOT / "probe-test.elf"
    run(build.tool("gcc"), *build.FLAGS, "-nostdlib", "-static",
        "-Wl,--gc-sections,--no-relax,--build-id=none,-e,_start",
        ROOT / "test_rail_probe.c", BOOT / "src/bootstrap.c",
        ROOT / "rail_probe.c", BOOT / "src/memory.c", "-lgcc", "-o", elf)
    if os.name == "nt":
        run("wsl", "--exec", "qemu-riscv32", linux_path(elf))
    else:
        run("qemu-riscv32", str(elf))
    elf.unlink()
    build.main()
    first = (ROOT / "package/Mini-G22.bin").read_bytes()
    build.main()
    assert (ROOT / "package/Mini-G22.bin").read_bytes() == first
    meta = json.loads((ROOT / "package/metadata.json").read_text())
    assert meta["asic_access_enabled"] is False
    assert meta["final_rail_write_readback_qualified"] is False
    assert meta["packed_app_sha256"] == sha256(first).hexdigest()
    assert meta["packed_app_sha256"] == REVIEWED_IMAGE_SHA256
    disasm = (ROOT / "package/app.disasm.txt").read_text()
    for token in ("<full_boot_main>", "<g1_c0_page1_raw_word>", "<full_bootstrap_rails_clocks_adc>"):
        assert token in disasm, token
    for token in ("<g1_reset_asic_gates>", "<g1_init_asic_banks>", "<g1_configure_asic_mode>"):
        assert token not in disasm, token
    assert "# 11378 <g1_c0_page1_raw_word>" in disasm
    print("PASS C0 PAGE1 raw/failure/zero, B4/fallback skip, exact source rails, deterministic image")


if __name__ == "__main__":
    main()
