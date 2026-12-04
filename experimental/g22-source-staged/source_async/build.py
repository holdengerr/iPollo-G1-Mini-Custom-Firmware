"""Build held source-owned G22 applications with pinned async v3, v6, or v7 runtime."""

import json
from pathlib import Path
import runpy
import struct

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BOOT = ROOT / "experimental/g22-bootstrap"
HYBRID = HERE / "reference"
SUSTAINED = HERE / "reference_v6"
WATCHDOG = HERE / "reference_v7"
STAGED = HERE.parent / "first_staged"
TOOLS = runpy.run_path(str(STAGED / "build.py"))
COMMON = TOOLS["COMMON"]
FLAGS = (*COMMON["FLAGS"], "-fno-jump-tables")
tool, cmd, require, digest = COMMON["tool"], TOOLS["command"], TOOLS["require"], TOOLS["digest"]


def replace(source, substitutions):
    data = source.read_text(encoding="ascii")
    for old, new in substitutions:
        require(data.count(old) == 1, f"source anchor changed in {source}: {old}")
        data = data.replace(old, new)
    return data.encode("ascii")


def transform(work, reference):
    (work / "boot_entry.S").write_bytes(replace(BOOT / "src/app_entry.S", [
        (".global _start\n_start:", ".global boot_entry\nboot_entry:")]))
    (work / "boot_main.c").write_bytes(replace(BOOT / "src/boot_main.c", [
        ("void full_target_boot_io(struct boot_io *);", "void full_target_boot_io(struct boot_io *);\nvoid source_async_handoff(void);"),
        ("    witness(0x46430001u);\n", ""),
        ("    witness(0x46430002u);\n", ""),
        ("    g1_reset_asic_gates();\n    g1_init_asic_banks();\n    g1_configure_asic_mode(1u);\n"
         "    witness(0x46430003u);\n    __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");\n"
         "    seam_layout_entry_c();", "    source_async_handoff();\n    __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");")]))
    replacements = (("uint16_t", "sensor0", "g1_sample_sensor0_bcd", "0x164c4u"),
                    ("uint16_t", "sensor1", "g1_sample_sensor1_bcd", "0x16674u"),
                    ("void", "gate_clocks", "g1_set_clock_control_words", "0x16070u"))
    pairs = [(f"static {kind} {name}(void) {{ {'return ' if kind != 'void' else ''}"
              f"(({kind} (*)(void))(uintptr_t){address})(); }}",
              f"extern {kind} {replacement}(void);\n"
              f"static {kind} {name}(void) {{ {'return ' if kind != 'void' else ''}{replacement}(); }}")
             for kind, name, replacement, address in replacements]
    (work / "async_runtime.c").write_bytes(replace(reference / "async_runtime.c", pairs))


def build_app(work):
    bootstrap_sources = [BOOT / "src" / (stem + ".c") for stem in
                         ("bootstrap", "target_io", "regulator_bus", "runtime", "asic", "calibration", "app_softfloat", "memory")]
    sources = [work / "boot_entry.S", work / "boot_main.c", work / "async_runtime.c", HERE / "seam.S",
               HERE / "handoff.c", HYBRID / "async_core.c", BOOT / "src/endpoint.S", *bootstrap_sources]
    objects = []
    for source in sources:
        # The endpoint source is byte-identical. Keep its original object label in the ELF symbol table.
        name = "d_runtime_v2_endpoint.o" if source.name == "endpoint.S" else source.stem + ".o"
        cmd([tool("gcc"), *FLAGS, "-DBOOT_ALLOW_UNQUALIFIED_RAILS=1", "-I", str(BOOT / "src"),
             "-I", str(HYBRID), "-c", str(source), "-o", name], work)
        objects.append(name)
    cmd([tool("gcc"), *FLAGS, "-nostdlib", "-static", "-T", str(HERE / "app.ld"),
         "-Wl,--gc-sections,--no-relax,--build-id=none,-Map=app.map", *objects, "-lgcc", "-o", "app.elf"], work)
    require(not cmd([tool("nm"), "-u", "app.elf"], work).strip(), "application has unresolved references")
    cmd([tool("objcopy"), "-O", "binary", "--only-section=.text", "app.elf", "app.code"], work)
    symbols = {}
    for line in cmd([tool("nm"), "-n", "app.elf"], work).splitlines():
        address, _, name = line.split()
        symbols[name] = int(address, 16)
    text = (work / "app.code").read_bytes()
    end = symbols["app_code_end"]
    require(len(text) == end - 0x10000 and end < 0x1f000, "application code bounds")
    require(text[-12:] == struct.pack("<III", 0x5b960537, 0xcd350513, 0x00008067), "endpoint canary changed")
    disasm = cmd([tool("objdump"), "-d", "app.elf"], work)
    for name in ("g1_sample_sensor0_bcd", "g1_sample_sensor1_bcd", "g1_set_clock_control_words",
                 "g1_reset_asic_gates", "g1_init_asic_banks", "g1_configure_asic_mode", "seam_layout_entry_c"):
        require(f"<{name}>" in disasm and name in symbols, f"missing linked source implementation: {name}")
    (work / "app.disasm.txt").write_bytes(disasm.encode("ascii"))
    return text, symbols


def pack(work, text, staged):
    app, loader = "Mini-G22", "Mini-G22-Loader"
    (work / f"{app}.bin").write_bytes(TOOLS["APP_DATA"].ljust(0xd000, b"\x00") + text)
    (work / f"{app}.txt").write_bytes(f"0x00010000\n0x{0x10000 + len(text):08x}\n0x00003000\n0x00003004\n".encode())
    for extension in ("bin", "txt"):
        (work / f"{loader}.{extension}").write_bytes(staged[f"{loader}.{extension}"])
    loader_text = staged["loader.code"]
    crcs = [f"{COMMON['crc_loaded_words'](span):08x}" for span in
            (text, TOOLS["APP_DATA"], loader_text, TOOLS["LOADER_DATA"])]
    expected_writes = (len(text) + len(loader_text)) // 4 + 2
    require(TOOLS["native_replay"](work, app, loader) == crcs + [str(expected_writes)], "native packet replay differs")
    return crcs, expected_writes


def build(work, staged, runtime_version=3):
    reference = {3: HYBRID, 6: SUSTAINED, 7: WATCHDOG}[runtime_version]
    transform(work, reference)
    text, symbols = build_app(work)
    crcs, writes = pack(work, text, staged)
    verify = runpy.run_path(str(HERE / "replay.py"))["verify"]
    receipts = verify(work, reference, HYBRID, BOOT / "src", FLAGS, tool, cmd, real_reset=runtime_version == 7)
    metadata = {"offline_only": True, "cold_boot_qualified": False, "async_max_work": 8 if runtime_version == 3 else 64,
                "app_start": "0x10000", "app_end": hex(symbols["app_code_end"]),
                "session_end": hex(symbols["session_end"]), "crc_quartet": crcs,
                "native_packet_count": writes, **receipts}
    if runtime_version == 6:
        metrics = runpy.run_path(str(HERE / "v6_trace.py"))
        metadata.update(metrics["verify_v6"](work, reference, cmd))
    if runtime_version == 7:
        metrics = runpy.run_path(str(HERE / "v7_trace.py"))
        metadata.update(metrics["verify_v7"](work, reference, cmd))
    (work / "validation.json").write_bytes((json.dumps(metadata, indent=2) + "\n").encode())
    names = ("app.elf", "app.map", "app.code", "app.disasm.txt", "Mini-G22.bin", "Mini-G22.txt",
             "Mini-G22-Loader.bin", "Mini-G22-Loader.txt", "validation.json")
    return {name: (work / name).read_bytes() for name in names}
