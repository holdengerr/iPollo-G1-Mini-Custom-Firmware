"""Compile source-only G22 bootstrap images; no vendor prefix or loader input."""

from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
SRC = ROOT / "src"
OUT = ROOT / "build"
DEFAULT_BIN = Path(r"C:\Espressif\tools\riscv32-esp-elf\esp-14.2.0_20251107\riscv32-esp-elf\bin")


def tool(name):
    key = "G1_RISCV_TOOL_BIN"
    base = Path(os.environ[key]) if key in os.environ else DEFAULT_BIN
    local = base / ("riscv32-esp-elf-" + name + (".exe" if os.name == "nt" else ""))
    if local.exists():
        return str(local)
    found = shutil.which("riscv32-esp-elf-" + name)
    if found:
        return found
    raise FileNotFoundError(f"set {key} to RV32 toolchain bin directory")


FLAGS = (
    "-march=rv32i_zicsr", "-mabi=ilp32", "-mno-relax", "-msmall-data-limit=0",
    "-std=c11", "-Os", "-Wall", "-Wextra", "-Werror", "-g0", "-ffreestanding",
    "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-fstack-usage",
)


def crc_loaded_words(data):
    if len(data) % 4:
        raise AssertionError("CRC input must contain complete RV32 words")
    crc = 0xffffffff
    for start in range(0, len(data), 4):
        word = int.from_bytes(data[start:start + 4], "little")
        for _ in range(32):
            top = bool(crc & 0x80000000)
            crc = (crc << 1) & 0xffffffff
            if top:
                crc ^= 0x04c11db7
            if word & 0x80000000:
                crc ^= 0x04c11db7
            word = (word << 1) & 0xffffffff
    return crc


def run(*arguments):
    result = subprocess.run([str(value) for value in arguments],
                            capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError(result.stderr.strip() or result.stdout.strip())
    return result.stdout


def compile_app(allow_rails):
    profile = "source-app-work-unqualified" if allow_rails else "source-app-bootstrap-held"
    objects = []
    files = (
        "app_entry.S", "boot_main.c", "bootstrap.c", "target_io.c", "regulator_bus.c",
        "runtime.c", "asic.c", "calibration.c", "app_softfloat.c",
        "thermal_continuous_runtime.c", "full_work_dispatch.c",
        "seam_rx.c", "one_work.c", "engine.c", "endpoint.S", "memory.c",
    )
    for name in files:
        source = SRC / name
        output = OUT / (profile + "-" + source.stem + ".o")
        run(tool("gcc"), *FLAGS, f"-DBOOT_ALLOW_UNQUALIFIED_RAILS={int(allow_rails)}",
            "-DCONT_MAX_WORK=2", "-I", SRC, "-c", source, "-o", output)
        objects.append(output)
    elf = OUT / (profile + ".elf")
    run(tool("gcc"), *FLAGS, "-nostdlib", "-static", "-T", ROOT / "app.ld",
        "-Wl,--gc-sections,--no-relax,--build-id=none", f"-Wl,-Map={OUT / (profile + '.map')}",
        *objects, "-lgcc", "-o", elf)
    image = OUT / (profile + ".bin")
    run(tool("objcopy"), "-O", "binary", "--only-section=.text", elf, image)
    symbols = run(tool("nm"), "-n", elf)
    disassembly = run(tool("objdump"), "-d", elf).splitlines()
    disassembly[1] = profile + ".elf:     file format elf32-littleriscv"
    (OUT / (profile + ".disasm.txt")).write_text("\n".join(disassembly) + "\n", encoding="ascii")
    code = image.read_bytes()
    if len(code) == 0 or 0x10000 + len(code) >= 0x1f000:
        raise AssertionError("source-only app exceeds code region")
    if "_start" not in symbols or "full_boot_main" not in symbols:
        raise AssertionError("entry or bootstrap missing")
    if allow_rails and "seam_layout_entry_c" not in symbols:
        raise AssertionError("work runtime missing")
    metadata = {
        "profile": profile, "source_only": True, "vendor_prefix_bytes": 0,
        "offline_only": True, "first_executable_boot_selection_qualified": False,
        "regulator_final_setpoints_independently_measured": False,
        "allow_unqualified_rails": allow_rails, "work_limit": 2 if allow_rails else 0,
        "entry": "0x10000", "code_end": hex(0x10000 + len(code)),
        "image_sha256": sha256(code).hexdigest(), "elf_sha256": sha256(elf.read_bytes()).hexdigest(),
        "app_code_crc": f"{crc_loaded_words(code):08x}",
    }
    (OUT / (profile + ".json")).write_text(json.dumps(metadata, indent=2) + "\n", encoding="ascii")
    (OUT / (profile + ".layout-proposal.txt")).write_text(
        f"0x00010000\n0x{0x10000 + len(code):08x}\n0x00003000\n0x00003000\n",
        encoding="ascii")
    return metadata


def compile_loader():
    stem = "source-loader-unqualified"
    objects = []
    for name in ("loader_entry.S", "loader_main.c"):
        source = SRC / name
        output = OUT / (stem + "-" + source.stem + ".o")
        run(tool("gcc"), *FLAGS, "-c", source, "-o", output)
        objects.append(output)
    elf = OUT / (stem + ".elf")
    run(tool("gcc"), *FLAGS, "-nostdlib", "-static", "-T", ROOT / "loader.ld",
        "-Wl,--gc-sections,--no-relax,--build-id=none", *objects, "-lgcc", "-o", elf)
    image = OUT / (stem + ".bin")
    run(tool("objcopy"), "-O", "binary", "--only-section=.text", elf, image)
    code = image.read_bytes()
    if not code or 0x1000 + len(code) >= 0x3000:
        raise AssertionError("source-only loader exceeds code region")
    lines = run(tool("objdump"), "-d", elf).splitlines()
    lines[1] = stem + ".elf:     file format elf32-littleriscv"
    (OUT / (stem + ".disasm.txt")).write_text("\n".join(lines) + "\n", encoding="ascii")
    metadata = {"profile": stem, "source_only": True, "vendor_prefix_bytes": 0,
                "offline_only": True, "boot_selection_qualified": False,
                "host_download_protocol_qualified_for_this_loader": False,
                "entry": "0x1000", "code_end": hex(0x1000 + len(code)),
                "image_sha256": sha256(code).hexdigest(),
                "loader_code_crc": f"{crc_loaded_words(code):08x}"}
    (OUT / (stem + ".json")).write_text(json.dumps(metadata, indent=2) + "\n", encoding="ascii")
    (OUT / (stem + ".layout-proposal.txt")).write_text(
        f"0x00001000\n0x{0x1000 + len(code):08x}\n0x0001e000\n0x0001e000\n",
        encoding="ascii")
    return metadata


if __name__ == "__main__":
    OUT.mkdir(exist_ok=True)
    reports = [compile_app(False), compile_app(True), compile_loader()]
    paths = sorted(path for path in OUT.iterdir() if path.is_file() and
                   (path.name.startswith("source-app-") or
                    path.name.startswith("source-loader-")))
    (OUT / "SHA256SUMS").write_text("\n".join(
        f"{sha256(path.read_bytes()).hexdigest()}  {path.name}" for path in paths) + "\n",
        encoding="ascii")
    print(json.dumps(reports, indent=2))
