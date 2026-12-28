"""Audit an isolated source Sensor0 callback with frozen hour-v8 instructions."""

import argparse
from collections import deque
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import sys
import tempfile

HERE = Path(__file__).resolve().parent
CALLBACKS = HERE.parent / "g22-hybrid-callbacks-v1"
PINS = {
    "build.py": "0e89b489bf56c2d3f2dca3cdb0fba9f06158fa355dd669fda5a62c37c1b547cb",
    "lifecycle.py": "91f05411b302b873bd23470309a9c89786d3db379e682d82be84b150040cd797",
    "replay.py": "7cb853debe508f61224458ac7f81cd6ec22b433d945a0742e664678c56250155",
    "callback_io.c": "f5179941c3f436481235d88357ff1a3dd64cef9336fd8c0cef7d1215f2dcf243",
}
OLD_SENSOR, STOCK_SENSOR1, STOCK_GATE, OLD_DELAY = 0x164C4, 0x16674, 0x16070, 0x10774
APP_END, SENSOR_SEAM, DATA_BASE = 0x1983C, 0x18418, 0x3000
ADC, BASE, TRIM = 0x41200000, 0x6FE0, 0x6FE8
GATE = [(1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001)]
RUN = (1, 0x41000000, 4, 1)


def references():
    for name, digest in PINS.items():
        assert sha256((CALLBACKS / name).read_bytes()).hexdigest() == digest, name
    return tuple(runpy.run_path(str(CALLBACKS / name))
                 for name in ("build.py", "replay.py", "lifecycle.py"))


def compile_sensor(layout, work):
    work.mkdir()
    ld = work / "sensor.ld"
    ld.write_text("""
OUTPUT_ARCH(riscv)
ENTRY(g1_sample_sensor0_bcd)
SECTIONS
{
    .text 0x1983c : { *(.text .text.*) . = ALIGN(4); }
    .unexpected : { *(.rodata* .srodata* .data* .sdata* .bss* .sbss* .got* COMMON) }
    /DISCARD/ : { *(.comment .eh_frame* .note*) }
}
ASSERT(ADDR(.text) + SIZEOF(.text) <= 0x1f000, "sensor code crosses loader data")
ASSERT(SIZEOF(.unexpected) == 0, "unexpected data or literal pool")
""", encoding="ascii", newline="\n")
    files = ("calibration.c", "app_softfloat.c", "runtime.c")
    boot = layout["SOURCE"]
    src = boot / "src"
    manifest = dict((name, digest) for digest, name in (line.split("  ", 1) for line in
                    (boot / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines()))
    for name in files:
        assert sha256((src / name).read_bytes().replace(b"\r\n", b"\n")).hexdigest() == manifest["src/" + name]
    gcc = layout["BOOT"]["tool"]("gcc")
    run = layout["run"]
    flags = (*layout["BOOT"]["FLAGS"], "-fno-jump-tables")
    elf, text = work / "sensor.elf", work / "sensor.text"
    run([gcc, *flags, "-I", str(src), "-nostdlib", "-static", "-T", str(ld),
         "-Wl,--gc-sections,--no-relax,--build-id=none", *(str(src / name) for name in files),
         str(CALLBACKS / "callback_io.c"), "-lgcc", "-o", str(elf)], work)
    tools = layout["BOOT"]["tool"]
    run([tools("objcopy"), "-O", "binary", "--only-section=.text", str(elf), str(text)], work)
    symbols = {fields[2]: int(fields[0], 16)
               for line in run([tools("nm"), "-n", str(elf)], work).splitlines()
               if len(fields := line.split()) == 3}
    assert "g1_sample_sensor1_bcd" not in symbols and "g1_set_clock_control_words" not in symbols
    assert {"g1_sample_sensor0_bcd", "g1_spin_delay", "g1_sensor_convert"} <= symbols.keys()
    assert not run([tools("nm"), "-u", str(elf)], work).strip()
    return text.read_bytes(), symbols


def qemu_conversion_envelope(layout, work):
    boot = layout["SOURCE"]
    reference = boot / "tests/reference"
    src = boot / "src"
    tools, flags = (layout["BOOT"][name] for name in ("tool", "FLAGS"))
    command = layout["BOOT"]["run"]
    renamed = work / "renamed-reference.o"
    helper_names = ("g1_initialize_adc_baseline", "g1_validate_adc_trims", "g1_clock_adc_startup",
                    "g1_sample_sensor0_bcd", "g1_sample_sensor1_bcd")
    helper_renames = [f"-D{name}=reference_{name}" for name in helper_names]
    command(tools("gcc"), *flags, "-I", reference, "-Dg1_sensor_convert=reference_convert", *helper_renames,
            "-c", reference / "calibration.c", "-o", renamed)
    elf = work / "envelope.elf"
    command(tools("gcc"), *flags, "-I", src, "-nostdlib", "-static",
            "-Wl,--gc-sections,--no-relax,--build-id=none,-e,_start",
            HERE / "conversion_envelope.c", src / "calibration.c", renamed,
            src / "app_softfloat.c", src / "memory.c", "-lgcc", "-o", elf)
    if sys.platform == "win32":
        target = command("wsl", "--exec", "wslpath", "-u", elf).strip()
        command("wsl", "--exec", "qemu-riscv32", target)
    else:
        command("qemu-riscv32", elf)


def patch_model(layout, baseline, text, entry):
    assert len(baseline) == APP_END - DATA_BASE
    assert APP_END <= entry < APP_END + len(text)
    stock_word = struct.unpack_from("<I", baseline, SENSOR_SEAM - DATA_BASE)[0]
    assert stock_word == 0x000780E7
    assert layout["stock_call_target"](baseline, (0x183EC, 0x183F8)) == OLD_SENSOR
    assert layout["stock_call_target"](baseline, (0x18378, 0x1837C)) == STOCK_SENSOR1
    assert layout["stock_call_target"](baseline, (0x17ECC, 0x17ED0)) == STOCK_GATE
    word = layout["jal"](SENSOR_SEAM, entry, 1)
    assert layout["decode_call"](word, SENSOR_SEAM) == (entry, 1)
    patched = bytearray(baseline)
    struct.pack_into("<I", patched, SENSOR_SEAM - DATA_BASE, word)
    assert {pc & ~3 for pc, (before, after) in enumerate(zip(baseline, patched), DATA_BASE)
            if before != after} == {SENSOR_SEAM}
    return bytes(patched) + text, word


class SampleBlocked(Exception):
    """Modeled read did not return."""


def test_acquisition(replay, old, patched, symbols):
    class Acquisition(replay):
        def __init__(self, image, samples, baseline, trims, delay, blocked=None):
            super().__init__(image, (0, 0), baseline=baseline, trims=trims)
            self.adc_input = deque(samples)
            self.delay_entry = delay
            self.acquisition = []
            self.delays = []
            self.blocked = blocked
            self.read_count = 0

        def observe(self, address, width, write=None):
            if address == ADC + 0x10 and write is None:
                self.read_count += 1
                if self.read_count == self.blocked:
                    raise SampleBlocked
                self.ports[address] = self.adc_input.popleft()
            result = super().observe(address, width, write)
            self.acquisition.append((int(write is not None), address, width, result))
            return result

        def read(self, address, width):
            value = super().read(address, width)
            if address in (BASE, TRIM, TRIM + 1):
                self.acquisition.append((0, address, width, value))
            return value

        def step(self):
            if self.pc == self.delay_entry:
                self.delays.append(self.r[10])
            super().step()

    routes = ((old, OLD_SENSOR, OLD_DELAY),
              (patched, symbols["g1_sample_sensor0_bcd"], symbols["g1_spin_delay"]))
    scenarios = [
        ("masked_varying_samples", (0xFFFFF400, 0x800002AA, 0x155, 0xFFFFFFFF), 19, (2, 9, 4, 5)),
        ("maximum_startup_delta", (1023,) * 4, -4096, (0, 0, 0, 0)),
        ("minimum_wrapped_delta", (0,) * 4, 4088, (0, 0, 0, 0)),
        ("zero_delta", (0, 1, 2, 3), 6, (0, 0, 0, 0)),
        ("trim_subtraction_wrap", (0,) * 4, 0, (80, 0, 0, 0)),
        ("trim_addition_after_wrapped_delta", (0,) * 4, 1, (0, 80, 0, 0)),
        ("equal_trim_distinct_bytes", (818, 819, 820, 821), -9, (80, 80, 3, 4)),
    ]
    report = {}
    for name, reads, baseline, trims in scenarios:
        expected = [(1, ADC, 4, 0), (1, ADC + 0x14, 4, 0),
                    *((0, ADC + 0x10, 4, word) for word in reads),
                    (0, BASE, 4, baseline & 0xFFFFFFFF), (1, ADC, 4, 5),
                    (0, TRIM, 1, trims[0]), (0, TRIM + 1, 1, trims[1])]
        original, candidate = [Acquisition(app, reads, baseline, trims, delay).execute(entry)
                               for app, entry, delay in routes]
        assert original.acquisition == candidate.acquisition == expected, name
        assert original.delays == candidate.delays == [100, 50, 50, 50, 50]
        assert original.r[10] == candidate.r[10], (name, original.r[10], candidate.r[10])
        report[name] = {"adc_and_calibration_events": len(expected),
                        "packed_bcd": f"0x{candidate.r[10]:04x}"}
    for blocked in range(1, 5):
        for app, entry, delay in routes:
            state = Acquisition(app, (820, 821, 822, 823), 0, (0, 0, 0, 0), delay, blocked)
            try:
                state.execute(entry)
            except SampleBlocked:
                assert len(state.acquisition) == 2 + blocked - 1
                assert state.delays == [100] + [50] * (blocked - 1)
                assert state.acquisition[-1] != (1, ADC, 4, 5)
            else:
                raise AssertionError("Blocked ADC read returned")
    return report


def test_callers(replay, model, lifecycle, old, patched, sensor_entry):
    report = {}
    for name, pc, adc, override, expect_run, expect_gate in (
            ("stage_normal", 0x183E8, (820, 820), {}, True, False),
            ("stage_invalid_bcd_veto", 0x183E8, (820, 820), {0x1841C: 0x15FA}, False, True),
            ("retained_sensor1_trip", 0x18334, (820, 1000), {}, False, True)):
        left, right = [replay(blob, adc, overrides=override).execute(pc) for blob in (old, patched)]
        assert left.trace == right.trace and left.r[10] == right.r[10]
        session = model["SESSION"]
        assert left.ram[session:session+0x364] == right.ram[session:session+0x364]
        assert (RUN in right.trace) == expect_run and (right.trace[-2:] == GATE) == expect_gate
        assert (sensor_entry in right.fetched) == (pc == 0x183E8) and OLD_SENSOR not in right.fetched
        assert (STOCK_GATE in right.fetched) == expect_gate
        assert (STOCK_SENSOR1 in right.fetched) == (pc == 0x18334)
        report[name] = {"events": len(right.trace), "run": expect_run, "stock_gate": expect_gate}
    before, after = (lifecycle["lifecycle"](blob) for blob in (old, patched))
    assert before[0].trace == after[0].trace and before[1:] == after[1:]
    assert sensor_entry in after[0].fetched and STOCK_SENSOR1 in after[0].fetched
    assert OLD_SENSOR not in after[0].fetched
    report["work_to_ack"] = {"events": len(after[0].trace), "uart_bytes": len(after[1])}
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path, help="externally supplied frozen hour-v8 app")
    args = parser.parse_args()
    layout, model, lifecycle = references()
    baseline = layout["pinned"](args.baseline, layout["HOUR_SHA"])
    with tempfile.TemporaryDirectory(prefix="g22-sensor0-only-") as temp:
        work = Path(temp)
        text, symbols = compile_sensor(layout, work / "first")
        assert (text, symbols) == compile_sensor(layout, work / "repeat")
        qemu_conversion_envelope(layout, work)
    sensor_entry = symbols["g1_sample_sensor0_bcd"]
    assert len(text) == 3380 and sensor_entry == 0x19aac
    assert sha256(text).hexdigest() == "47a90cc25631107958fab84b81f33cf27c563ca39ddad7128d712836eeb73364"
    patched, word = patch_model(layout, baseline, text, sensor_entry)
    replay = model["Replay"]
    print(json.dumps({"baseline_app_sha256": layout["HOUR_SHA"], "retarget_pc": hex(SENSOR_SEAM),
                      "retarget_word": f"0x{word:08x}", "sensor_entry": hex(sensor_entry),
                      "append_bytes": len(text), "source_text_sha256": sha256(text).hexdigest(),
                      "modeled_source_arithmetic_inputs": 12277, "blocked_adc_reads": 4,
                      "acquisition": test_acquisition(replay, baseline, patched, symbols),
                      "callers": test_callers(replay, model, lifecycle, baseline, patched, sensor_entry)}, indent=2))


if __name__ == "__main__":
    main()
