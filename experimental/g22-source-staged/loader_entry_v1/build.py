"""Reproduce the held source-owned loader entry and replay its only data access."""

import json
from pathlib import Path
import runpy
import struct
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
FIRST_DIR = HERE.parent / "first_staged"
FIRST = runpy.run_path(str(FIRST_DIR / "build.py"))
WITNESS = 0x7394e265
DATA_ANCHOR = 0xd6682b17
SLOT = 0x4f000208
STOCK_ENTRY_WORD = 0x0140006f
CODE_WORDS = (STOCK_ENTRY_WORD, 0x4f0002b7, 0x20828293, 0x7394e337,
              0x26530313, 0x0062a023, 0x0000006f)
PC_TRACE = (0x1000, 0x1014, 0x1018, 0x101c, 0x1020, 0x1024, 0x1028)
require = FIRST["require"]


def replay(code):
    words = tuple(struct.unpack_from("<I", code, pc - 0x1000)[0] for pc in PC_TRACE)
    require(words == CODE_WORDS, "entry instruction words differ")
    require(code[4:0x14] == bytes(0x10) and code[0x2c:] == bytes(0x204),
            "unreachable padding differs")
    cpu = FIRST["cpu"]
    outcomes = {}
    for case in ("normal", "before-store", "visible-store-interrupted"):
        model = cpu.Machine(SimpleNamespace(data=b"", code=code, loader_code=code, symbols={}))
        model.pc = 0x1000
        model.r = [0, *(0x10101010 + index for index in range(1, 32))]
        registers, csrs = model.r.copy(), model.csrs.copy()
        writes, reached = [], []

        def read(address, width):
            raise ValueError(f"unexpected {width}-byte data read at {address:#x}")

        def write(address, width, value):
            writes.append((address, width, value))
            if case == "visible-store-interrupted":
                raise cpu.FixtureInterrupted()

        model.read, model.write = read, write
        old_base = cpu.APP_START
        cpu.APP_START = 0x1000
        try:
            for pc in PC_TRACE:
                require(model.pc == pc, "unexpected runtime control flow")
                if case == "before-store" and pc == 0x1024:
                    break
                reached.append(pc)
                model.step()
            else:
                require(case == "normal" and model.pc == 0x1028, "expected park differs")
        except cpu.FixtureInterrupted:
            require(case == "visible-store-interrupted", "unexpected interruption")
        finally:
            cpu.APP_START = old_base
        require(writes == ([] if case == "before-store" else [(SLOT, 4, WITNESS)]),
                "unexpected data/MMIO trace")
        require(model.csrs == csrs and all(model.r[index] == value for index, value in enumerate(registers)
                                            if index not in (5, 6)), "non-scratch state changed")
        outcomes[case] = {"reached_pcs": [hex(pc) for pc in reached], "witness_visible": bool(writes),
                          "park_modeled": case == "normal"}
    return outcomes


def build(work, first_stage):
    common = FIRST["COMMON"]
    tool, flags, command = common["tool"], common["FLAGS"], FIRST["command"]
    command([tool("gcc"), *flags, "-c", str(HERE / "entry.S"), "-o", "loader-entry.o"], work)
    command([tool("gcc"), *flags, "-nostdlib", "-static", "-Wl,--defsym=IMAGE_ENTRY=0x1000",
             "-Wl,--gc-sections,--no-relax,--build-id=none,-Map=loader.map", "-T",
             str(FIRST_DIR / "entry.ld"), "loader-entry.o", "-o", "loader.elf"], work)
    command([tool("objcopy"), "-O", "binary", "--only-section=.text", "loader.elf", "loader.code"], work)
    disassembly = command([tool("objdump"), "-d", "loader.elf"], work).encode("ascii")
    code = (work / "loader.code").read_bytes()
    require(len(code) == len(first_stage["loader.code"]) == 0x230, "loader span differs from first-staged")
    data = struct.pack("<I", DATA_ANCHOR)
    packed = {name: first_stage[name] for name in ("Mini-G22.bin", "Mini-G22.txt", "Mini-G22-Loader.txt")}
    packed["Mini-G22-Loader.bin"] = code.ljust(0x1e000, b"\0") + data
    for name, content in packed.items():
        (work / name).write_bytes(content)
    checksums = FIRST["native_replay"](work, "Mini-G22", "Mini-G22-Loader")
    require(len(checksums) == 5 and checksums[:2] == ["add386f2", "8498c803"] and checksums[4] == "157",
            "native image preparation or packet count differs")
    crc = common["crc_loaded_words"]
    require(checksums[2:4] == [f"{crc(span):08x}" for span in (code, data)], "independent CRC differs")
    require(WITNESS not in {0xdeadbeef, 0x5f3eb671, *(int(word, 16) for word in checksums[:4])},
            "witness collides with CRC or baseline")
    validation = {"offline_only": True, "word_crc_quartet": checksums[:4], "native_mock_writes": 157,
                  "stock_and_control_entry_word": f"{STOCK_ENTRY_WORD:08x}", "loader_data_anchor": f"{DATA_ANCHOR:08x}",
                  "witness": f"{WITNESS:08x}", "rv32_control": replay(code)}
    return {**packed, "app.elf": first_stage["app.elf"], "app.code": first_stage["app.code"],
            "loader.elf": (work / "loader.elf").read_bytes(), "loader.map": (work / "loader.map").read_bytes(),
            "loader.code": code, "loader.disasm.txt": disassembly,
            "validation.json": (json.dumps(validation, indent=2) + "\n").encode("ascii")}
