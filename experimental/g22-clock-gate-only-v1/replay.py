"""Exact frozen hour-v8 replay of one source-owned clock-gate callback."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import tempfile

HERE = Path(__file__).resolve().parent
REFERENCE = HERE.parent / "g22-hybrid-callbacks-v1"
PINS = {
    "build.py": "0e89b489bf56c2d3f2dca3cdb0fba9f06158fa355dd669fda5a62c37c1b547cb",
    "lifecycle.py": "91f05411b302b873bd23470309a9c89786d3db379e682d82be84b150040cd797",
    "replay.py": "7cb853debe508f61224458ac7f81cd6ec22b433d945a0742e664678c56250155",
}
GATE_PAIR = [(1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001)]
ORIGINAL, APP_END, WRAPPER, SEAM, DATA_BASE = 0x16070, 0x1983C, 0x17ECC, 0x17ED4, 0x3000
SENSORS = {0x164C4, 0x16674}
RUN = (1, 0x41000000, 4, 1)


def load_references():
    for name, pin in PINS.items():
        assert sha256((REFERENCE / name).read_bytes()).hexdigest() == pin, name
    return tuple(runpy.run_path(str(REFERENCE / name))
                 for name in ("build.py", "replay.py", "lifecycle.py"))


def compile_gate(layout, directory, source):
    directory.mkdir()
    c_file, ld_file, elf, code = (directory / name for name in
                                   ("clock_gate.c", "gate.ld", "gate.elf", "gate.code"))
    c_file.write_bytes(source)
    ld_file.write_text("""
OUTPUT_ARCH(riscv)
ENTRY(g1_set_clock_control_words)
SECTIONS
{
    .text 0x1983c : { *(.text .text.*) }
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* .got* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(g1_set_clock_control_words == 0x1983c, "gate entry drift")
ASSERT(SIZEOF(.unexpected) == 0, "data dependency")
""", encoding="ascii", newline="\n")
    tools = layout["BOOT"]["tool"]
    registers = layout["SOURCE"] / "src"
    source_header = (registers / "direct_regs.h").read_bytes().replace(b"\r\n", b"\n")
    assert sha256(source_header).hexdigest() == (
        "a7acb587bf43b2c0570c7b766b093d803e2e55c7c99e313e98e04b2a9c299106")
    layout["run"]([tools("gcc"), *layout["BOOT"]["FLAGS"], "-I", str(registers),
                   "-fno-jump-tables", "-nostdlib", "-static", "-T", str(ld_file),
                   "-Wl,--gc-sections,--no-relax,--build-id=none", str(c_file), "-o", str(elf)],
                  directory)
    layout["run"]([tools("objcopy"), "-O", "binary", "--only-section=.text", str(elf), str(code)],
                  directory)
    words = tuple(word for (word,) in struct.iter_unpack("<I", code.read_bytes()))
    assert len(words) == 6 and words[-1] == 0x00008067
    assert [word & 0x7f for word in words] == [0x37, 0x37, 0x13, 0x23, 0x23, 0x67]
    return code.read_bytes(), words


def model_image(layout, frozen, callback):
    assert len(frozen) == APP_END - DATA_BASE
    assert struct.unpack_from("<I", frozen, SEAM - DATA_BASE)[0] == 0x00078067
    assert layout["stock_call_target"](frozen, (WRAPPER, WRAPPER + 4)) == ORIGINAL
    assert struct.unpack_from("<I", frozen, 0x18384 - DATA_BASE)[0] == 0x000780E7
    assert struct.unpack_from("<I", frozen, 0x18418 - DATA_BASE)[0] == 0x000780E7
    word = layout["jal"](SEAM, APP_END, 0)
    assert layout["decode_call"](word, SEAM) == (APP_END, 0)
    view = bytearray(frozen)
    struct.pack_into("<I", view, SEAM - DATA_BASE, word)
    assert {offset & ~3 for offset, (a, b) in
            enumerate(zip(frozen, view), start=DATA_BASE) if a != b} == {SEAM}
    return bytes(view) + callback, word


class IncompleteStore(Exception):
    """Fixture stops at a selected MMIO call site, without simulating recovery."""


def verify_blocked_stores(replay, baseline, model):
    class Interrupted(replay):
        def __init__(self, blob, blocked):
            super().__init__(blob, (820, 820))
            self.blocked = blocked

        def observe(self, address, width, write=None):
            if write is not None and address == self.blocked:
                raise IncompleteStore
            return super().observe(address, width, write)

    for index, (_, address, _, _) in enumerate(GATE_PAIR):
        for blob in (baseline, model):
            state = Interrupted(blob, address)
            try:
                state.execute(WRAPPER)
            except IncompleteStore:
                assert state.trace == GATE_PAIR[:index]
            else:
                raise AssertionError("Blocked store returned in model")


def measure(model, phase, baseline, patched):
    replay = model["Replay"]
    scenarios = {
        "direct_tail_return": (WRAPPER, (820, 820), {}, False, True, None),
        "valid_sensor0_and_run": (0x183E8, (820, 820), {}, False, False, True),
        "invalid_sensor0_veto": (0x183E8, (820, 820), {0x1841C: 0x15FA}, False, True, False),
        "normal_sensor1": (0x18334, (820, 820), {}, False, False, True),
        "high_sensor1": (0x18334, (820, 1000), {}, False, True, False),
        "exact_trip_sensor1": (0x18334, (820, 820), {0x18388: 0x1951}, False, True, False),
        "invalid_sensor1": (0x18334, (820, 820), {0x18388: 0x15FA}, False, True, False),
        "held_at_clear_boundary": (0x18334, (820, 820), {0x18388: 0x1650}, True, False, False),
        "held_below_clear_boundary": (0x18334, (820, 820), {0x18388: 0x1649}, True, False, True),
    }
    report = {}
    for name, (start, adc, injected, held, expect_gate, result) in scenarios.items():
        original, candidate = (replay(blob, adc, overrides=injected, thermal_hold=held).execute(start)
                               for blob in (baseline, patched))
        assert original.trace == candidate.trace and original.sample_words == candidate.sample_words, name
        assert bool(ORIGINAL in original.fetched) == expect_gate
        assert bool(APP_END in candidate.fetched) == expect_gate and ORIGINAL not in candidate.fetched
        assert original.fetched & SENSORS == candidate.fetched & SENSORS
        assert (candidate.trace[-2:] == GATE_PAIR) == expect_gate and candidate.r[1] == model["RET"]
        session = model["SESSION"]
        assert original.ram[session:session+0x364] == candidate.ram[session:session+0x364]
        if result is not None:
            assert original.r[10] == candidate.r[10] == int(result)
        if start == 0x183E8:
            assert (RUN in candidate.trace) == result
        if start == WRAPPER:
            assert candidate.trace == GATE_PAIR and candidate.low == model["STACK"]
            assert candidate.ram == original.ram and candidate.r[2] == model["STACK"]
        report[name] = {"initial_pc": hex(start), "ordered_io_events": len(candidate.trace),
                        "visited_original_sensors": [hex(pc) for pc in sorted(candidate.fetched & SENSORS)],
                        "original_instruction_count": original.step_count,
                        "candidate_instruction_count": candidate.step_count, "gate_writes": expect_gate}
    verify_blocked_stores(replay, baseline, patched)
    left, right = (phase["lifecycle"](image) for image in (baseline, patched))
    assert left[0].trace == right[0].trace and left[1:] == right[1:]
    assert not {ORIGINAL, APP_END} & right[0].fetched and SENSORS <= right[0].fetched
    report["work_to_ack"] = {"ordered_io_events": len(right[0].trace), "uart_bytes": len(right[1])}
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path, help="externally supplied hour-v8 app")
    args = parser.parse_args()
    layout, replay, phase = load_references()
    baseline = layout["pinned"](args.baseline, layout["HOUR_SHA"])
    source = (HERE / "clock_gate.c").read_bytes()
    with tempfile.TemporaryDirectory(prefix="g22-clock-gate-only-replay-") as temporary:
        root = Path(temporary)
        helper, words = compile_gate(layout, root / "first", source)
        assert compile_gate(layout, root / "second", source) == (helper, words)
        flipped = source.replace(b"PRIMARY_GATE", b"FIRST_GATE").replace(
            b"SECONDARY_GATE", b"PRIMARY_GATE").replace(b"FIRST_GATE", b"SECONDARY_GATE")
        negative, _ = compile_gate(layout, root / "reversed", flipped)
    patched, patch_word = model_image(layout, baseline, helper)
    reversed_view, _ = model_image(layout, baseline, negative)
    negative_trace = replay["Replay"](reversed_view, (820, 820)).execute(WRAPPER).trace
    assert negative_trace == list(reversed(GATE_PAIR)) and negative_trace != GATE_PAIR
    print(json.dumps({"baseline_app_sha256": layout["HOUR_SHA"],
                      "patch_pc": hex(SEAM), "modeled_patch_word": f"0x{patch_word:08x}",
                      "source_entry": hex(APP_END), "source_bytes": len(helper),
                      "source_words": [f"0x{word:08x}" for word in words],
                      "exact_gate_transactions": GATE_PAIR,
                      "reversed_stores_distinguished": True, "blocked_stores_distinguished": True,
                      "scenarios": measure(replay, phase, baseline, patched)}, indent=2))


if __name__ == "__main__":
    main()
