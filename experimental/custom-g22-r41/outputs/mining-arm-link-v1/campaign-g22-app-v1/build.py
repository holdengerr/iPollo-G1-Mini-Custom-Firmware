"""Compile one private G22 app for offline inspection. No loader or device transport."""

from hashlib import sha256
import json
import os
import sys
from pathlib import Path
import shutil
import struct
import subprocess
import stack
import re
from collections import Counter
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parent

FLAGS = (
    "-march=rv32i_zicsr",
    "-mabi=ilp32",
    "-mno-relax",
    "-msmall-data-limit=0",
    "-std=c11",
    "-Os",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-g0",
    "-ffreestanding",
    "-fno-builtin",
    "-ffunction-sections",
    "-fdata-sections",
    "-fstack-usage",
    "-fno-jump-tables",
)


def command(work, *argv):
    return subprocess.run(
        argv, cwd=work, check=True, timeout=60, text=True, stdout=subprocess.PIPE
    ).stdout


def compiler(tool):
    name = "riscv32-esp-elf-" + tool
    path = os.environ.get("G1_RISCV_TOOL_BIN")
    if path:
        return Path(path) / (name + (".exe" if os.name == "nt" else ""))
    found = shutil.which(name)
    if found:
        return found
    if os.name == "nt":
        return Path(
            r"C:\Espressif\tools\riscv32-esp-elf\esp-14.2.0_20251107\riscv32-esp-elf\bin"
        ) / (name + ".exe")
    raise SystemExit("Set G1_RISCV_TOOL_BIN to the RV32 compiler directory")


def external_sources(work):
    """Import only the listed unmodified source bytes. Never invoke a sibling builder."""
    firmware = Path(
        os.environ.get(
            "G1M_CUSTOM_FIRMWARE_ROOT", ROOT.parents[2] / "g1m-custom-firmware"
        )
    )
    sources = {
        "adapters": Path(
            os.environ.get("G22_BOOT_ADAPTERS", ROOT.parent / "perf-engine/build")
        ),
        "bootstrap": firmware / "experimental/g22-bootstrap/src",
    }
    for key, files in json.loads((ROOT / "external.json").read_text()).items():
        target = work / key
        target.mkdir()
        for name, digest in files.items():
            if Path(name).name != name or Path(name).suffix not in (
                ".c",
                ".h",
                ".S",
            ):
                raise SystemExit(f"Unexpected external file type {name}")
            data = (sources[key] / name).read_bytes()
            if sha256(data).hexdigest() != digest:
                raise SystemExit(f"External source changed in {key}/{name}")
            (target / name).write_bytes(data)


def link(work):
    external_sources(work)
    adapter = work / "adapters"
    boot = work / "bootstrap"
    mcu = ROOT / "mcu"
    proto = ROOT / "protocol"
    sources = (
        adapter / "boot_entry.S",
        adapter / "boot_main.c",
        mcu / "async_runtime.c",
        mcu / "clock_unbound.c",
        mcu / "seam.S",
        mcu / "handoff.c",
        mcu / "rail_guard.c",
        proto / "transport.c",
        boot / "endpoint.S",
        mcu / "bootstrap.c",
        boot / "target_io.c",
        boot / "regulator_bus.c",
        adapter / "runtime.c",
        adapter / "asic.c",
        boot / "calibration.c",
        boot / "app_softfloat.c",
        boot / "memory.c",
    )
    obj = []
    gcc = compiler("gcc")
    lib = Path(command(work, gcc, "-march=rv32i_zicsr_zifencei", "-mabi=ilp32",
                       "-print-libgcc-file-name").strip()).resolve()
    assert sha256(lib.read_bytes()).hexdigest() == ("1d35501010d9bb43732e0738d68ae24189069849ad7970f23834bc6926769598" if sys.platform.startswith("linux") else "75e254065128ec73c29f5cf0cc5dca25ee778682f1da0380c2a52c6ef7d35277")
    for src in sources:
        dest = src.stem + ".o"
        command(
            work, gcc, *FLAGS, "-I", boot, "-I", proto, "-I", mcu, "-c", src, "-o", dest
        )
        obj.append(dest)
    command(
        work,
        gcc,
        *FLAGS,
        "-nostdlib",
        "-static",
        "-T",
        mcu / "app.ld",
        "-Wl,--gc-sections,--no-relax,--build-id=none",
        *obj,
        lib,
        "-o",
        "app.elf",
    )
    assert not command(work, compiler("nm"), "-u", "app.elf").strip()
    names = command(work, compiler("nm"), "-n", "app.elf")
    symbols = {
        name: int(addr, 16) for addr, _, name in map(str.split, names.splitlines())
    }
    command(
        work,
        compiler("objcopy"),
        "-O",
        "binary",
        "--only-section=.text",
        "app.elf",
        "app.code",
    )
    code = (work / "app.code").read_bytes()
    assert len(code) == symbols["app_code_end"] - 0x10000
    assert code[-12:] == struct.pack("<III", 0x5B960537, 0xCD350513, 0x00008067)
    assert symbols["state"] == 0x4300 and symbols["session_end"] <= 0x5000 - 768
    identity = dict(
        app_code_sha256=sha256(code).hexdigest(),
        app_bytes=len(code),
        session_bytes=symbols["session_end"] - symbols["state"],
        gap_before_boot_stack=0x5000 - symbols["session_end"],
    )
    disassembly = command(work, compiler("objdump"), "-d", "app.elf")
    emitter = disassembly.split("<emit_one>:")[1].split("\n\n")[0]
    _, test, store = emitter.split("fence")
    assert "4f000494" in test and "andi\ta5,a5,64" in test and "beqz" in test
    assert store.count("\tsw\t") == 1 and "4f000480" in store
    assert disassembly.count("<source_stop_control>") == 2
    stop = next(n for n in symbols if n.startswith("stop_runtime"))
    body = disassembly.split(f"<{stop}>:")[1].split("\n\n")[0]
    assert (
        body.count("fence") == 2
        and "<source_stop_control>" in body.split("fence")[1]
    )
    # Both the C stop and trap must redirect nested exceptions before MMIO.
    leaf = symbols["source_stop_control"]
    trap = symbols["async_fault"]
    park = symbols["async_no_retry"]
    assert not ((trap | park) & 3)
    assert park == trap + 17 * 4
    # Straight-line leaf, then a self-loop. Check the linked PC-relative
    # target, the two fenced stores and the existing terminal fault marker.
    assert trap == leaf + 13 * 4
    controls = (
        0x30529073, 0x0ff0000f,
        0x400002b7, 0x10028293, 0x00010337, 0x00130313,  # t0 = primary, t1 = 0x10001
        0x0062a023, 0x0ff0000f, 0x0062ac23, 0x0ff0000f,  # offsets 0 and 24
    )
    assert struct.unpack_from("<13I", code, leaf - 0x10000) == (
        0x00000297, 0x07828293, *controls, 0x00008067,  # mtvec = leaf + 120, ret
    )
    assert struct.unpack_from("<18I", code, trap - 0x10000) == (
        0x00000297, 0x04428293, *controls,  # mtvec = trap + 68
        0x4f0002b7, 0x20828293, 0x674c1337, 0x20330313,
        0x0062a023, 0x0000006f,
    )
    return identity


def inspect_text(work):
    dis=command(work,compiler("objdump"),"-d","-z","-M","no-aliases","app.elf")
    allowed=set(("lui auipc jal jalr beq bne blt bge bltu bgeu lb lh lw lbu lhu sb sh sw "
                 "addi slti sltiu xori ori andi slli srli srai add sub sll slt sltu xor srl sra or and "
                 "fence csrrw csrrs csrrc csrrwi csrrsi csrrci mret").split())
    code=(work/"app.code").read_bytes()
    bad=Counter()
    instructions=0
    pos=0
    for line in dis.splitlines():
        match=re.match(r"^\s*([0-9a-f]+):\s+([0-9a-f]{4,8})\s+(\S+)",line)
        if not match:
            continue
        addr,raw,op=match.groups()
        data=bytes.fromhex(raw)[::-1]
        assert int(addr,16)==0x10000+pos and code[pos:pos+len(data)]==data, line
        pos+=len(data)
        instructions+=1
        if len(data)!=4 or op not in allowed:
            bad[op]+=1
    assert pos==len(code)
    return {"instructions":instructions,"outside_subset":dict(bad)}


def audit(work):
    result = link(work)
    isa = inspect_text(work)
    assert not isa["outside_subset"]
    text = command(work, compiler("objdump"), "-d", "-M", "no-aliases", "app.elf")
    # objdump sometimes attaches a stale address to an indirect callback.
    # Retain the instruction and check its identity before removing the comment.
    lines = text.splitlines()
    for i, line in enumerate(lines):
        if "jalr" in line and "# " in line and "auipc" not in lines[i-1]:
            assert "ra,0(a6)" in line and "<app_code_end+" in line
            assert int(line.split()[1], 16) == 0x000800e7
            assert next(v for v in reversed(lines[:i]) if v.endswith(">:")).endswith(
                "<source_core_rail_guard>:")
            lines[i] = line.split("#")[0].rstrip()
    bound = stack.analyze(work, result["app_code_sha256"], "\n".join(lines))
    assert bound["max_with_irq"] <= 480 and bound["callback_sites"] == 24
    assert result["session_bytes"] == 2560 and result["gap_before_boot_stack"] == 768
    return dict(result, instructions=isa["instructions"], stack=bound["max_with_irq"],
                clock="unavailable", compiler=command(work, compiler("gcc"), "-dumpfullversion").strip())


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Assertions required")
    with TemporaryDirectory() as tmp:
        report = audit(Path(tmp))
        print(json.dumps(report, indent=2))
        assert report["app_code_sha256"] == "babc51002643c4d2d9c77dbb050f0d73d0ffb946548ab75c93f23b9bd02ba722"
