"""Replay an isolated source Sensor1 acquisition through hour-v8 protection."""

import argparse
from collections import deque
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct
import tempfile

HERE = Path(__file__).resolve().parent
SENSOR0 = HERE.parent / "g22-sensor0-only-v1"
CALLBACKS = HERE.parent / "g22-hybrid-callbacks-v1"
PINS = {
    SENSOR0 / "replay.py": "d6efbf1ced209c137c2cb9b64f864d8373914ff1eb2b8b9ae5d47c13bd4210da",
    SENSOR0 / "conversion_envelope.c": "73ca1e647f3528a0f33c9f1971a0e79f99cc3581d6d49a9146ca69e5cf60a1ed",
    CALLBACKS / "callbacks.ld": "557bea51d63ea79ed880466f5cc8cfea71cec636af38431ecb6a440e2a038be6",
}
STOCK_SENSOR, STOCK_SENSOR0, STOCK_GATE, STOCK_DELAY = 0x16674, 0x164C4, 0x16070, 0x10774
SEAM, RETURN_PC, PROTECTION = 0x18384, 0x18388, 0x18334
DATA_BASE, APP_END = 0x3000, 0x1983C
ADC, BASE, TRIM = 0x41200020, 0x6FE0, 0x6FEA
COUNT_OFF, HOLD_OFF = 0x344, 0x348
GATE = [(1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001)]


def references():
    for path, digest in PINS.items():
        if sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError(f"Replay dependency changed: {path}")
    sensor0 = runpy.run_path(str(SENSOR0 / "replay.py"))
    return (sensor0, *sensor0["references"]())


def compile_sensor1(layout, work):
    work.mkdir()
    link = (CALLBACKS / "callbacks.ld").read_bytes()
    assert link.count(b"ENTRY(g1_sample_sensor0_bcd)") == 1
    link = link.replace(b"ENTRY(g1_sample_sensor0_bcd)", b"ENTRY(g1_sample_sensor1_bcd)")
    (work / "callbacks.ld").write_bytes(link)
    (work / "callback_io.c").write_bytes((CALLBACKS / "callback_io.c").read_bytes())
    # Use a fresh function namespace so the parent profile and Sensor0 test
    # retain their own original link configuration.
    compiler = runpy.run_path(str(CALLBACKS / "build.py"))["compile_callbacks"]
    compiler.__globals__.update(HERE=work, CALLS={SEAM: layout["CALLS"][SEAM]})
    text, symbols = compiler(work)
    assert "g1_sample_sensor0_bcd" not in symbols and "g1_set_clock_control_words" not in symbols
    assert {"g1_sample_sensor1_bcd", "g1_sensor_convert", "g1_spin_delay"} <= symbols.keys()
    return text, symbols


def patch_model(layout, baseline, text, entry):
    assert len(baseline) == APP_END - DATA_BASE and APP_END <= entry < APP_END + len(text)
    assert struct.unpack_from("<I", baseline, SEAM - DATA_BASE)[0] == 0x000780E7
    assert layout["stock_call_target"](baseline, (0x18378, 0x1837C)) == STOCK_SENSOR
    assert layout["stock_call_target"](baseline, (0x183EC, 0x183F8)) == STOCK_SENSOR0
    assert layout["stock_call_target"](baseline, (0x17ECC, 0x17ED0)) == STOCK_GATE
    word = layout["jal"](SEAM, entry, 1)
    assert layout["decode_call"](word, SEAM) == (entry, 1)
    patched = bytearray(baseline)
    struct.pack_into("<I", patched, SEAM - DATA_BASE, word)
    assert {pc & ~3 for pc, (a, b) in enumerate(zip(baseline, patched), DATA_BASE) if a != b} == {SEAM}
    return bytes(patched) + text, word


class SampleBlocked(Exception):
    """The model stops at an ADC read before that load returns."""


def acquisition_class(replay, session):
    class Acquisition(replay):
        def __init__(self, image, words, baseline, trims, delay, *, count=0, hold=False,
                     bad_bcd=None, blocked=None):
            overrides = {} if bad_bcd is None else {RETURN_PC: bad_bcd}
            super().__init__(image, (820, 0), baseline=baseline, trims=trims, overrides=overrides,
                             thermal_hold=hold)
            struct.pack_into("<I", self.ram, session + COUNT_OFF, count)
            self.adc = deque(words)
            self.delay_entry = delay
            self.acquisition = []
            self.delays = []
            self.load_index = 0
            self.blocked = blocked

        def observe(self, address, width, write=None):
            if address == ADC + 0x10 and write is None:
                self.load_index += 1
                if self.load_index == self.blocked:
                    raise SampleBlocked
                self.ports[address] = self.adc.popleft()
            value = super().observe(address, width, write)
            if address in (ADC, ADC + 0x10, ADC + 0x14):
                self.acquisition.append((write is not None, address, width, value))
            return value

        def read(self, address, width):
            value = super().read(address, width)
            if address in (BASE, TRIM, TRIM + 1):
                self.acquisition.append((False, address, width, value))
            return value

        def step(self):
            if self.pc == self.delay_entry:
                self.delays.append(self.r[10])
            super().step()

    return Acquisition


def expected_acquisition(words, baseline=0, trims=(0, 0, 0, 0)):
    return [(True, ADC, 4, 0), (True, ADC + 0x14, 4, 0),
            *((False, ADC + 0x10, 4, raw) for raw in words),
            (False, BASE, 4, baseline & 0xFFFFFFFF), (True, ADC, 4, 5),
            (False, TRIM, 1, trims[2]), (False, TRIM + 1, 1, trims[3])]


def source_routes(left, right, symbols):
    return ((left, STOCK_DELAY), (right, symbols["g1_spin_delay"]))


def test_acquisition(acquisition, routes, entry):
    report = {}
    for name, words, baseline, trims in (
            ("mixed_and_masked", (0x800003FF, 0xABCD0173, 0x553, 0xFFFFFFFF), 19, (22, 33, 2, 9)),
            ("minimum_wrapped_delta", (0,)*4, 4088, (0, 0, 0, 0)),
            ("maximum_delta", (1023,)*4, -4096, (0, 0, 0, 0)),
            ("trim_underflow", (0,)*4, 0, (0, 0, 80, 0))):
        old, new = [acquisition(blob, words, baseline, trims, delay).execute(sensor_pc)
                    for (blob, delay), sensor_pc in zip(routes, (STOCK_SENSOR, entry))]
        assert old.acquisition == new.acquisition == expected_acquisition(words, baseline, trims)
        assert old.delays == new.delays == [100, 50, 50, 50, 50]
        assert old.r[10] == new.r[10]
        report[name] = {"events": len(new.acquisition), "packed_bcd": hex(new.r[10])}
    return report


def test_protection(acquisition, routes, session, entry):
    # The threshold cases use ADC-derived values from the full callback.
    # The invalid-BCD case injects a result after the callback returns.
    tests = [
        ("normal", (820,)*4, 0, False, None, 0x1472, True, False, False),
        ("real_high", (1000,)*4, 0, False, None, 0x2176, False, True, True),
        ("real_below_trip", (942, 942, 942, 943), 0, False, None, 0x1950, True, False, False),
        ("real_exact_trip", (942, 942, 942, 944), 0, False, None, 0x1951, False, True, True),
        ("invalid_digit_below_trip", (820,)*4, 0, False, 0x15FA, 0x1472, False, True, True),
        ("hold_at_clear_boundary", (865, 865, 865, 867), 0, True, None, 0x1650, False, True, False),
        ("hold_above_clear_boundary", (865, 865, 865, 868), 0, True, None, 0x1651, False, True, False),
        ("clear_below_boundary", (865, 865, 865, 866), 0, True, None, 0x1649, True, False, False),
        ("interval_trip", (942, 942, 942, 944), 65535, False, None, 0x1951, False, True, True),
        ("cached_hold_no_adc", (), 1, True, None, None, False, True, False),
        ("cached_clear_no_adc", (), 1, False, None, None, True, False, False),
    ]
    report = {}
    for name, words, count, hold, malformed, raw, allowed, next_hold, gate in tests:
        old, new = [acquisition(blob, words, 0, (0, 0, 0, 0), delay, count=count, hold=hold,
                                bad_bcd=malformed).execute(PROTECTION) for blob, delay in routes]
        assert old.trace == new.trace and old.sample_words == new.sample_words == ([] if raw is None else [raw])
        assert old.acquisition == new.acquisition == (expected_acquisition(words) if words else [])
        assert old.delays == new.delays == ([100, 50, 50, 50, 50] if words else [])
        assert old.r[10] == new.r[10] == int(allowed)
        assert old.ram[session+HOLD_OFF] == new.ram[session+HOLD_OFF] == int(next_hold)
        assert struct.unpack_from("<I", new.ram, session + COUNT_OFF)[0] == (1 if words else 2)
        assert (new.trace[-2:] == GATE) == gate and (STOCK_GATE in new.fetched) == gate
        assert bool(STOCK_SENSOR in old.fetched) == bool(entry in new.fetched) == bool(words)
        assert STOCK_SENSOR not in new.fetched
        decision_input = malformed if malformed is not None else raw
        report[name] = {"sample_bcd": None if raw is None else hex(raw),
                        "protection_bcd": None if decision_input is None else hex(decision_input),
                        "permitted": allowed,
                        "thermal_hold": next_hold, "stock_gate_called": gate}
    return report


def test_interrupted_calls(acquisition, routes, session):
    for hold in (False, True):
        for blocked in range(1, 5):
            for blob, delay in routes:
                sample = acquisition(blob, (930, 931, 932, 933), 0, (0, 0, 0, 0), delay,
                                     hold=hold, blocked=blocked)
                try:
                    sample.execute(PROTECTION)
                except SampleBlocked:
                    assert len(sample.acquisition) == 2 + blocked - 1
                    assert sample.delays == [100] + [50] * (blocked - 1)
                    assert RETURN_PC not in sample.fetched and STOCK_GATE not in sample.fetched
                    assert sample.ram[session + HOLD_OFF] == int(hold)
                else:
                    raise AssertionError("Blocked Sensor1 read returned")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path, help="externally supplied frozen hour-v8 app")
    args = parser.parse_args()
    sensor0, layout, model, lifecycle = references()
    baseline = layout["pinned"](args.baseline, layout["HOUR_SHA"])
    with tempfile.TemporaryDirectory(prefix="g22-sensor1-only-") as temporary:
        work = Path(temporary)
        text, symbols = compile_sensor1(layout, work / "first")
        assert (text, symbols) == compile_sensor1(layout, work / "repeat")
        sensor0["qemu_conversion_envelope"](layout, work)
    entry = symbols["g1_sample_sensor1_bcd"]
    text_digest = sha256(text).hexdigest()
    assert len(text) == 3384 and entry == 0x19aac
    assert text_digest == "cd0b4292b63981c67918a89efdb3d0678df1f31e93f9c89fae7665d903de7f3f"
    patched, word = patch_model(layout, baseline, text, entry)
    session = model["SESSION"]
    acquisition = acquisition_class(model["Replay"], session)
    routes = source_routes(baseline, patched, symbols)
    cases = test_acquisition(acquisition, routes, entry)
    protection = test_protection(acquisition, routes, session, entry)
    test_interrupted_calls(acquisition, routes, session)
    before, after = (lifecycle["lifecycle"](image) for image in (baseline, patched))
    assert before[0].trace == after[0].trace and before[1:] == after[1:]
    assert entry in after[0].fetched and STOCK_SENSOR0 in after[0].fetched
    assert STOCK_SENSOR not in after[0].fetched
    print(json.dumps({"baseline_app_sha256": layout["HOUR_SHA"], "retarget_pc": hex(SEAM),
                      "retarget_word": f"0x{word:08x}", "source_entry": hex(entry), "source_bytes": len(text),
                      "source_text_sha256": text_digest,
                      "modeled_source_arithmetic_inputs": 12277, "blocked_cases": 8,
                      "acquisition": cases, "protection": protection,
                      "work_to_ack": {"events": len(after[0].trace), "uart_bytes": len(after[1])}}, indent=2))


if __name__ == "__main__":
    main()
