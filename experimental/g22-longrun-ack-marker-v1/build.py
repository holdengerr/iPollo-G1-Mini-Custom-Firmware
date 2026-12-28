"""Build source-owned long-run image with full-generation ACK marker persistence."""

import argparse
import json
from pathlib import Path
import runpy
import struct
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
BOOT = ROOT / "experimental/g22-bootstrap"
STAGED = ROOT / "experimental/g22-source-staged/first_staged"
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


def verify_manifest(root, name):
    for line in (root / name).read_text(encoding="ascii").splitlines():
        expected, path = line.split("  ", 1)
        require(digest((root / path).read_bytes()) == expected, f"pinned dependency changed: {root / path}")


def transform(work):
    (work / "boot_entry.S").write_bytes(replace(BOOT / "src/app_entry.S", [
        (".global _start\n_start:", ".global boot_entry\nboot_entry:")]))
    (work / "boot_main.c").write_bytes(replace(BOOT / "src/boot_main.c", [
        ("void full_target_boot_io(struct boot_io *);", "void full_target_boot_io(struct boot_io *);\nvoid source_async_handoff(void);\nbool source_core_rail_guard(const struct boot_io *, const struct boot_observation *);"),
        ("#ifndef BOOT_ALLOW_UNQUALIFIED_RAILS\n#define BOOT_ALLOW_UNQUALIFIED_RAILS 0\n#endif\n\n", ""),
        ("    witness(0x46430001u);\n", ""),
        ("    witness(0x46430002u);\n", ""),
        ("#if !BOOT_ALLOW_UNQUALIFIED_RAILS\n"
         "    witness(0x4643ee01u);\n"
         "    __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");\n"
         "    return;\n"
         "#else\n"
         "    /* This source profile remains gated until rail targets and boot selection\n"
         "     * have an independent physical qualification. */\n"
         "    g1_reset_asic_gates();\n"
         "    g1_init_asic_banks();\n"
         "    g1_configure_asic_mode(1u);\n"
         "    witness(0x46430003u);\n"
         "    __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");\n"
         "    seam_layout_entry_c();\n"
         "#endif",
         "    if (!source_core_rail_guard(&io, &state)) {\n"
         "        witness(0x674c1301u);\n"
         "        __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");\n"
         "        return;\n"
         "    }\n"
         "    witness(0x674c1302u);\n"
         "    source_async_handoff();\n"
         "    __asm__ volatile(\"csrci mstatus, 8\" ::: \"memory\");")]))
    (work / "async_runtime.c").write_bytes((HERE / "async_runtime.c").read_bytes())
    asic_source = (BOOT / "src/asic.c").read_text(encoding="ascii")
    needle = "g1_wait_timer0_ticks(10u);"
    require(asic_source.count(needle) == 3, "ASIC initializer wait-site count changed")
    asic_source = asic_source.replace(needle, "source_asic_wait_timer0_ticks(10u);")
    asic_source = asic_source.replace('#include "firmware.h"',
                                      '#include "firmware.h"\nvoid source_asic_wait_timer0_ticks(uint16_t count);\nvoid source_service_core_mailbox(void);', 1)
    for old in (
        'mcu_write32(g1_bank_a_addr(bank, 0x84cu), 0x00003061u);',
        'mcu_write32(g1_bank_a_addr(bank, 0x954u), 0x07801e00u);',
        'mcu_write32(g1_bank_a_addr(bank, 0xad4u), 0x000000d9u);',
        'mcu_write32(g1_bank_b_addr(bank, 0x058u), 0x00600060u);',
    ):
        require(asic_source.count(old) == 1, f"ASIC boundary changed: {old}")
        asic_source = asic_source.replace(old, old + '\n        source_service_core_mailbox();')
    (work / "asic.c").write_bytes(asic_source.encode("ascii"))
    reset_source = (BOOT / "src/runtime.c").read_text(encoding="ascii")
    start = reset_source.index('void g1_reset_asic_gates(')
    end = reset_source.index('void g1_set_clock_control_words(', start)
    reset_body = reset_source[start:end]
    require(reset_body.count('g1_spin_delay(10000);') == 2 and
            reset_body.count('g1_spin_delay(100);') == 1, "reset wait anchors changed")
    reset_body = reset_body.replace('g1_spin_delay(10000);',
                                    'g1_spin_delay(10000);\n    source_service_core_mailbox();')
    reset_body = reset_body.replace('g1_spin_delay(100);',
                                    'g1_spin_delay(100);\n    source_service_core_mailbox();')
    reset_source = reset_source[:start] + reset_body + reset_source[end:]
    reset_source = reset_source.replace('#include "firmware.h"',
                                        '#include "firmware.h"\nvoid source_service_core_mailbox(void);', 1)
    (work / "runtime.c").write_bytes(reset_source.encode("ascii"))


def build_app(work):
    bootstrap_sources = [BOOT / "src" / (stem + ".c") for stem in
                         ("bootstrap", "target_io", "regulator_bus", "runtime", "asic", "calibration", "app_softfloat", "memory")]
    sources = [work / "boot_entry.S", work / "boot_main.c", work / "async_runtime.c", HERE / "seam.S",
               HERE / "handoff.c", HERE / "rail_guard.c", HERE / "async_core.c",
               BOOT / "src/endpoint.S", *[work / p.name if p.name in ("asic.c", "runtime.c") else p for p in bootstrap_sources]]
    objects = []
    for source in sources:
        name = "d_runtime_v2_endpoint.o" if source.name == "endpoint.S" else source.stem + ".o"
        cmd([tool("gcc"), *FLAGS, "-I", str(BOOT / "src"),
             "-I", str(HERE), "-c", str(source), "-o", name], work)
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


def pack(work, text):
    app, loader = "Mini-G22", "Mini-G22-Loader"
    (work / f"{app}.bin").write_bytes(TOOLS["APP_DATA"].ljust(0xd000, b"\x00") + text)
    (work / f"{app}.txt").write_bytes(f"0x00010000\n0x{0x10000 + len(text):08x}\n0x00003000\n0x00003004\n".encode())
    loader_text = TOOLS["compile_image"](work, "loader", 0x1000)
    (work / f"{loader}.bin").write_bytes(loader_text.ljust(0x1e000, b"\x00") + TOOLS["LOADER_DATA"])
    (work / f"{loader}.txt").write_bytes(
        f"0x00001000\n0x{0x1000 + len(loader_text):08x}\n0x0001f000\n0x0001f004\n".encode("ascii"))
    crcs = [f"{COMMON['crc_loaded_words'](span):08x}" for span in
            (text, TOOLS["APP_DATA"], loader_text, TOOLS["LOADER_DATA"])]
    expected_writes = (len(text) + len(loader_text)) // 4 + 2
    require(TOOLS["native_replay"](work, app, loader) == crcs + [str(expected_writes)], "native packet replay differs")
    return crcs, expected_writes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", action="store_true", help="record or refresh this held candidate's artifacts")
    args = parser.parse_args()
    output = HERE / "build"
    verify_manifest(BOOT, "SOURCE_SHA256SUMS")
    with tempfile.TemporaryDirectory(prefix="g22-source-async-") as directory:
        work = Path(directory)
        transform(work)
        text, symbols = build_app(work)
        crcs, writes = pack(work, text)
        metadata = {"offline_only": True, "cold_boot_qualified": False, "async_max_work": 65535,
                    "ack_pending_timer3_full_generation_marker_preserved_from": 241,
                    "source_owned_bootstrap": True, "source_owned_asic_initializer": True,
                    "source_owned_runtime_callbacks": True, "mailbox_command": "c0:8b only",
                    "pre_a4_mailbox_service": True,
                    "core_rail_gate": {"family": "0xc0", "page": 1, "command": "0x8b",
                                         "range_raw": [950, 1150], "below_target_margin_raw": 10,
                                         "consecutive_good": 2, "maximum_reads": 8,
                                         "physical_voltage_measured": False},
                    "physical_source_pipeline_qualified": False,
                    "app_start": "0x10000", "app_end": hex(symbols["app_code_end"]),
                    "session_end": hex(symbols["session_end"]), "crc_quartet": crcs,
                    "native_packet_count": writes}
        (work / "validation.json").write_bytes((json.dumps(metadata, indent=2) + "\n").encode())
        names = ("boot_entry.S", "boot_main.c", "async_runtime.c", "asic.c", "runtime.c",
                 "app.elf", "app.map", "app.code", "app.disasm.txt", "Mini-G22.bin",
                 "Mini-G22.txt", "Mini-G22-Loader.bin", "Mini-G22-Loader.txt",
                 "loader.elf", "loader.map", "loader.code", "loader.disasm.txt",
                 "validation.json")
        payloads = {name: (work / name).read_bytes() for name in names}
        payloads["SHA256SUMS"] = "".join(f"{digest(data)}  {name}\n" for name, data in sorted(payloads.items())).encode()
        if args.record:
            output.mkdir(exist_ok=True)
            for name, data in payloads.items():
                (output / name).write_bytes(data)
        else:
            require(all((output / name).read_bytes() == data for name, data in payloads.items()), "rebuild identity differs")
    print((output / "validation.json").read_text(), end="")


if __name__ == "__main__":
    main()
