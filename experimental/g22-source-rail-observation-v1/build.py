"""Build the isolated C0 PAGE-1 raw telemetry application; no device access."""

from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
BOOTSTRAP = HERE.parent / "g22-bootstrap"
SRC = BOOTSTRAP / "src"
OUT = HERE / "package"
DEFAULT_BIN = Path(r"C:\Espressif\tools\riscv32-esp-elf\esp-14.2.0_20251107\riscv32-esp-elf\bin")
SOURCES = (
    "app_entry.S", "boot_main.c", "bootstrap.c", "target_io.c",
    "regulator_bus.c", "runtime.c", "asic.c", "calibration.c",
    "app_softfloat.c", "thermal_continuous_runtime.c", "full_work_dispatch.c",
    "seam_rx.c", "one_work.c", "engine.c", "endpoint.S", "memory.c",
    "rail_probe.c",
)
FLAGS = (
    "-march=rv32i_zicsr", "-mabi=ilp32", "-mno-relax", "-msmall-data-limit=0",
    "-std=c11", "-Os", "-Wall", "-Wextra", "-Werror", "-g0",
    "-ffreestanding", "-fno-builtin", "-ffunction-sections", "-fdata-sections",
    "-fno-jump-tables", "-I", str(HERE), "-I", str(SRC),
)


def tool(name):
    base = Path(os.environ.get("G1_RISCV_TOOL_BIN", str(DEFAULT_BIN)))
    local = base / ("riscv32-esp-elf-" + name + (".exe" if os.name == "nt" else ""))
    if local.exists():
        return str(local)
    found = shutil.which("riscv32-esp-elf-" + name)
    if found:
        return found
    raise FileNotFoundError("set G1_RISCV_TOOL_BIN to the pinned RV32I toolchain bin")


def run(*args):
    p = subprocess.run([str(x) for x in args], capture_output=True, text=True, timeout=60)
    if p.returncode:
        raise RuntimeError(p.stderr or p.stdout)
    return p.stdout


def crc_words(data):
    if len(data) % 4:
        raise ValueError("unaligned CRC span")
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


def main():
    OUT.mkdir(exist_ok=True)
    objects = []
    for name in SOURCES:
        source = HERE / name if name in ("boot_main.c", "rail_probe.c") else SRC / name
        obj = OUT / (name.replace(".", "_") + ".o")
        run(tool("gcc"), *FLAGS, "-c", source, "-o", obj)
        objects.append(obj)
    elf = OUT / "app.elf"
    linker_map = OUT / "app.map"
    run(tool("gcc"), *FLAGS, "-nostdlib", "-static", "-T", BOOTSTRAP / "app.ld",
        "-Wl,--gc-sections,--no-relax,--build-id=none", "-Wl,-Map=" + str(linker_map),
        *objects, "-lgcc", "-o", elf)
    code_path = OUT / "app.code"
    run(tool("objcopy"), "-O", "binary", "--only-section=.text", elf, code_path)
    code = code_path.read_bytes()
    if not code or len(code) % 4 or 0x10000 + len(code) >= 0x1f000:
        raise AssertionError("bad app code bounds")
    disasm = run(tool("objdump"), "-d", elf)
    (OUT / "app.disasm.txt").write_text(disasm, encoding="ascii")
    symbols = run(tool("nm"), "-n", elf)
    if "_start" not in symbols or "full_boot_main" not in symbols:
        raise AssertionError("entry/main symbol missing")
    if "g1_reset_asic_gates" in symbols or "g1_init_asic_banks" in symbols:
        raise AssertionError("ASIC initializer unexpectedly linked")
    data = bytes.fromhex("e219b041")
    image = data.ljust(0xd000, b"\x00") + code
    (OUT / "Mini-G22.bin").write_bytes(image)
    (OUT / "Mini-G22.txt").write_text(
        f"0x00010000\n0x{0x10000 + len(code):08x}\n0x00003000\n0x00003004\n",
        encoding="ascii", newline="\n")
    meta = {
        "profile": "source-c0-page1-read-v1", "offline_only": True,
        "app_code_sha256": sha256(code).hexdigest(),
        "packed_app_sha256": sha256(image).hexdigest(),
        "app_code_crc": f"{crc_words(code):08x}",
        "app_data_crc": f"{crc_words(data):08x}",
        "app_code_bytes": len(code), "packed_app_bytes": len(image),
        "read_address_8bit": "0xc0", "selected_page": 1,
        "read_command": "0x8b", "read_width_bytes": 2,
        "asic_access_enabled": False,
        "final_rail_write_readback_qualified": False,
    }
    (OUT / "metadata.json").write_text(json.dumps(meta, indent=2) + "\n", encoding="ascii")
    names = ("app.elf", "app.map", "app.code", "app.disasm.txt", "Mini-G22.bin",
             "Mini-G22.txt", "metadata.json")
    (OUT / "SHA256SUMS").write_text(
        "".join(f"{sha256((OUT / name).read_bytes()).hexdigest()}  {name}\n" for name in names),
        encoding="ascii", newline="\n")
    print(json.dumps(meta, sort_keys=True))


if __name__ == "__main__":
    main()
