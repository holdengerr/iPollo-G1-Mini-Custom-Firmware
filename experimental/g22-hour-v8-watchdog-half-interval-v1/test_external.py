"""Exercise the actual frozen and half-interval RV32 watchdog paths."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct

from build_external import BASE_INTERVAL, BASE_STEM, EXPECTED, HERE, HOUR_PATH, INTERVAL, STEM, pinned, reproduce

REFERENCE = HERE.parent / "g22-hybrid-callbacks-v1"
APP_SHA = "3ec40a01cbe8df575aed3a2e286db2f95b2ea574992d11a6aef5379307d637a5"
READY, PROGRESS, RUN, META, WITNESS = 0x41000084, 0x41000030, 0x41000000, 0x4100002C, 0x4F000208
READY_ONCE, POLL, INITIALIZE, STAGE = 0x181A8, 0x18E00, 0x18B54, 0x183E8
READ_TURNS, BASELINE, SAMPLES = 0x354, 0x358, 0x35C
CHANGED, EQUAL, RESCUES, LIMIT, THERMAL_HOLD = 0x35E, 0x35F, 0x360, 0x361, 0x348
FLAT = 0x17428538
META_INITIAL = 0xA1230080
RESET_INITIAL = 0x1240
FLOW = {
    "reset": [(1, 0x40000100, 4, 0x10000), (1, 0x40000118, 4, 0x10000),
              (0, 0x400000A0, 4, RESET_INITIAL), (1, 0x400000A0, 4, RESET_INITIAL & ~0x40),
              (1, 0x400000A4, 4, 0), (0, 0x400000A0, 4, RESET_INITIAL & ~0x40),
              (1, 0x400000A0, 4, RESET_INITIAL), (1, 0x400000A4, 4, 0xFFFF),
              (1, 0x400000A4, 4, 0xFFFFFFFF)],
    "clear_and_relaunch": [(1, READY, 4, 0)] * 20 + [
        (0, META, 4, META_INITIAL), (1, META, 4, META_INITIAL + 0x10000), (1, RUN, 4, 1)],
}
PROGRESS_PAIR = [(0, READY, 4, 0), (0, PROGRESS, 4, FLAT)]


class Scenarios:
    def __init__(self, model, blob, boundary):
        self.model = model
        self.blob = blob
        self.session = model["SESSION"]
        self.work = model["WORK"]
        self.boundary = boundary

    def state(self, temperature=820):
        m = self.model["Replay"](self.blob, (820, temperature), baseline=0, trims=(0,)*4)
        self.set(m, 4, 1)
        self.set(m, BASELINE, FLAT)
        m.ports.update({READY: 0, PROGRESS: FLAT, META: META_INITIAL, 0x400000A0: RESET_INITIAL})
        return m

    def set(self, obj, offset, value, width=4):
        start = self.session + offset
        obj.ram[start:start+width] = value.to_bytes(width, "little")

    def get(self, obj, offset, width=4):
        start = self.session + offset
        return int.from_bytes(obj.ram[start:start+width], "little")

    def ready_turn(self, m):
        m.trace.clear()
        m.r[10:12] = [self.session, self.work + 0x300]
        m.execute(READY_ONCE)
        return m.trace

    def threshold_and_rescue(self):
        m = self.state()
        for i in range(1, 7):
            self.set(m, READ_TURNS, self.boundary - 2)
            assert self.ready_turn(m) == PROGRESS_PAIR[:1]
            assert self.get(m, READ_TURNS) == self.boundary - 1
            trace = self.ready_turn(m)
            assert self.get(m, SAMPLES, 2) == i
            assert self.get(m, READ_TURNS) == 0
            assert self.get(m, EQUAL, 1) == (i if i < 6 else 0)
            assert m.r[10] == 1
            if i < 6:
                assert trace == PROGRESS_PAIR
        expected = PROGRESS_PAIR + FLOW["reset"] + FLOW["clear_and_relaunch"]
        assert trace == expected + [(1, WITNESS, 4, 0x4DD70101)]
        assert self.get(m, RESCUES, 1) == 1 and self.get(m, LIMIT, 1) == 0
        return trace.copy()

    def hold_and_cap(self):
        for hold, prior_rescues, cap in ((True, 0, False), (False, 3, True)):
            m = self.state()
            self.set(m, THERMAL_HOLD, int(hold), 1)
            self.set(m, RESCUES, prior_rescues, 1)
            self.set(m, EQUAL, 5, 1)
            self.set(m, READ_TURNS, self.boundary - 1)
            assert self.ready_turn(m) == PROGRESS_PAIR and m.r[10] == 0
            assert self.get(m, RESCUES, 1) == prior_rescues
            assert self.get(m, LIMIT, 1) == int(cap)

    def changed_and_ready(self):
        m = self.state()
        m.ports[PROGRESS] = FLAT + 1
        self.set(m, EQUAL, 5, 1)
        self.set(m, READ_TURNS, self.boundary - 1)
        assert self.ready_turn(m) == [(0, READY, 4, 0), (0, PROGRESS, 4, FLAT + 1)]
        assert self.get(m, BASELINE) == FLAT + 1
        assert self.get(m, EQUAL, 1) == 0 and self.get(m, CHANGED, 1) == 1
        m.ports[READY] = 1
        self.set(m, READ_TURNS, self.boundary - 1)
        assert self.ready_turn(m) == [(0, READY, 4, 1), (1, WITNESS, 4, 0x4DC80001)]
        assert self.get(m, READ_TURNS) == self.boundary - 1

    def upstream_thermal_veto(self):
        m = self.state(temperature=1000)
        # Install the same real callbacks used by frozen-hour lifecycle replay.
        operations = 0x4800
        m.ram[operations:operations+32] = struct.pack(
            "<8I", self.session, STAGE, 0x17FD8, READY_ONCE, 0x18044, 0x18134, 0x18334, 0x18144)
        m.r[10:12] = [self.session, operations]
        m.execute(INITIALIZE)
        self.set(m, 0, 1)
        self.set(m, 4, 1)
        self.set(m, READ_TURNS, self.boundary - 1)
        m.trace.clear()
        m.r[10] = self.session
        m.execute(POLL)
        assert m.r[10] == 0 and self.get(m, THERMAL_HOLD, 1) == 1
        assert [addr for _, addr, _, _ in m.trace if addr in (READY, PROGRESS, RUN)] == []
        assert m.trace[-3:] == [
            (1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001), (1, WITNESS, 4, 0x4DCF0001)]

    def replacement_clears_history(self):
        m = self.state()
        for offset, value, width in (
                (READ_TURNS, self.boundary - 1, 4), (EQUAL, 5, 1), (RESCUES, 3, 1),
                (SAMPLES, 21, 2), (CHANGED, 1, 1), (LIMIT, 1, 1)):
            self.set(m, offset, value, width)
        m.r[10:12] = [self.session, self.work]
        m.execute(STAGE)
        assert m.r[10] == 1 and (1, RUN, 4, 1) in m.trace
        assert all(self.get(m, offset, width) == 0 for offset, width in (
            (READ_TURNS, 4), (EQUAL, 1), (RESCUES, 1), (SAMPLES, 2), (CHANGED, 1), (LIMIT, 1)))


def main(workspace):
    for name, digest in EXPECTED["model_sha256"].items():
        pinned(HERE.parent / name, digest)
    model = runpy.run_path(str(REFERENCE / "replay.py"))
    lifecycle = runpy.run_path(str(REFERENCE / "lifecycle.py"))["lifecycle"]
    outputs = reproduce(workspace)
    relative_app = HOUR_PATH / "package" / (BASE_STEM + ".bin")
    old = pinned(workspace / relative_app, EXPECTED["external_sha256"][relative_app.as_posix()])
    new = outputs[STEM + ".bin"]
    assert sha256(new).hexdigest() == APP_SHA
    for blob, limit, expected in ((old, BASE_INTERVAL, PROGRESS_PAIR[:1]), (new, INTERVAL, PROGRESS_PAIR)):
        cases = Scenarios(model, blob, limit)
        fixture = cases.state()
        cases.set(fixture, READ_TURNS, INTERVAL - 1)
        assert cases.ready_turn(fixture) == expected
    cases = [Scenarios(model, image, limit) for image, limit in ((old, BASE_INTERVAL), (new, INTERVAL))]
    assert cases[0].threshold_and_rescue() == cases[1].threshold_and_rescue()
    for case in cases:
        case.hold_and_cap()
        case.changed_and_ready()
        case.upstream_thermal_veto()
        case.replacement_clears_history()
    before, after = lifecycle(old), lifecycle(new)
    assert before[0].trace == after[0].trace and before[1:] == after[1:]
    print(json.dumps({"candidate_sha256": APP_SHA, "frozen_sample_turns": BASE_INTERVAL,
                      "candidate_sample_turns": INTERVAL, "flat_samples_for_rescue": 6,
                      "matched_rescue_events": len(PROGRESS_PAIR + FLOW["reset"] + FLOW["clear_and_relaunch"]) + 1,
                      "guard_cases": ["hold_veto", "rescue_cap", "progress_change", "ready_precedence",
                                      "sensor1_veto_before_ready", "replacement_history_reset"],
                      "ordinary_mmio_events": len(after[0].trace), "ordinary_uart_bytes": len(after[1]),
                      "modeled_only": True}, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", required=True, type=Path)
    main(parser.parse_args().workspace)
