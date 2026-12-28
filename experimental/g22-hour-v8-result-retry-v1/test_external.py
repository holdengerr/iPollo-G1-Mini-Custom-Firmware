"""Run exact held RV32I result retry paths against byte and MMIO fixtures."""

import argparse
from binascii import crc_hqx
import json
from pathlib import Path
import re
import runpy
import struct

from build_external import BASE_STEM, EXPECTED, HERE, HOUR_PATH, STEM, pinned, reproduce

MODEL_PATH = HERE.parent / "g22-hybrid-callbacks-v1/replay.py"
READY, REPORT, STATUS = 0x41000084, 0x4F000208, 0x4F000494
RESULT_WORDS = (0x4100008C, 0x41000088, *(0x41000100 + i * 4 for i in range(42)))
TIMER_EVENTS, HOLD = 0x350, 0x348
WAIT_TURNS, TIMER_ANCHOR, RETRIED, CACHE = 0x364, 0x368, 0x36A, 0x36B
STOP_GATES = [(1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001)]
ACK = bytes.fromhex("ff550500a5a5bb81")


def symbols(disasm):
    return {label.split(".")[0]: int(pc, 16)
            for pc, label in re.findall(r"(?m)^([0-9a-f]+) <([^>]+)>:", disasm)}


def crc_frame(data):
    return data + crc_hqx(data[2:], 0).to_bytes(2, "big")


def make_work(generation):
    return crc_frame(b"\xff\x55\x00\x00" + bytes((i * 7 + generation) & 255 for i in range(254)))


class Fixture:
    def __init__(self, model, image, syms, hot=False):
        self.symbols = syms
        self.session, self.work, self.uart = (model[k] for k in ("SESSION", "WORK", "UART"))
        send_loop = syms["send_bytes"] + 0x1C

        class Replay(model["Replay"]):
            tx_status_reads = 0
            tx_truncate_fixture = False

            def step(replay):
                # Execute the real TX timeout branch with two modeled attempts
                # after the first burst instead of running all 8M polls.
                if replay.tx_truncate_fixture and replay.pc == send_loop and replay.tx_status_reads == 0:
                    replay.r[12] = 3
                super().step()

            def observe(replay, addr, width, write=None):
                if replay.tx_truncate_fixture and addr == STATUS and write is None:
                    replay.tx_status_reads += 1
                    replay.ports[STATUS] = 0x40 if replay.tx_status_reads == 1 else 0
                return super().observe(addr, width, write)

        self.m = Replay(image, (820, 1000 if hot else 863), baseline=17, trims=(2, 3, 5, 4))
        self.trace = []
        ops = 0x4800
        callback_names = ("stage_run", "accept_reply", "ready_once", "collect", "send_result", "thermal_ok", "event")
        self.m.ram[ops:ops + 32] = struct.pack("<8I", self.session, *(syms[name] for name in callback_names))
        self.call("async_init", self.session, ops)

    def call(self, symbol, *args):
        self.m.trace.clear()
        self.m.step_count = 0
        self.m.r[10:10 + len(args)] = args
        self.m.execute(self.symbols[symbol])
        self.trace.extend(self.m.trace)
        return self.m.r[10], self.tx()

    def tx(self):
        return bytes(word for op, addr, _, word in self.m.trace if op and addr == self.uart)

    def get(self, offset, size=4):
        base = self.session + offset
        return int.from_bytes(self.m.ram[base:base + size], "little")

    def set(self, offset, value, size=4):
        base = self.session + offset
        self.m.ram[base:base + size] = value.to_bytes(size, "little")

    def work_input(self, generation):
        self.m.ram[self.work:self.work + 260] = make_work(generation)
        return self.call("async_accept_work", self.session, generation, self.work)

    def ack(self, ack=ACK):
        self.m.ram[self.work:self.work + 8] = ack
        return self.call("async_accept_ack", self.session, self.work)

    def proof(self, ordinal=1):
        self.m.ports[READY] = 1
        self.m.ports.update((addr, 0x10203040 + i * 0x101 + ordinal) for i, addr in enumerate(RESULT_WORDS))
        result, raw = self.call("async_poll_once", self.session)
        assert result == 1 and len(raw) == 186 and self.get(0) == 2
        assert raw[:4] == b"\xff\x55\x04\x00" and crc_frame(raw[:-2]) == raw
        return raw

    def retry(self, events, expect, tx=b""):
        self.set(TIMER_EVENTS, events, 2)
        assert self.call("retry_pending") == (expect, tx)
        assert all(addr in (STATUS, self.uart) for _, addr, _, _ in self.m.trace)
        assert self.get(0) in (0, 2)

    def cached(self):
        start = self.session + CACHE
        return bytes(self.m.ram[start:start + 186])

    def terminal(self, reason, generation=1):
        end = self.symbols["retry_pending"] - 4
        self.m.r[10] = reason
        self.m.pc = self.symbols["stop_retry"]
        self.m.trace.clear()
        for _ in range(128):
            if self.m.pc == end:
                break
            self.m.step()
            assert 0x5000 <= self.m.r[2] <= 0x6DC0
        assert self.m.pc == end, (reason, hex(self.m.pc), self.m.trace)
        assert self.m.trace == [(1, REPORT, 4, 0x4DEF0000 | reason << 8 | generation)] + STOP_GATES
        assert self.get(0) == 3 and self.get(4) == generation
        for _ in range(4):
            self.m.step()
            assert self.m.pc == end
        # Separately call the admission guard with the stopped RAM still set.
        self.m.r[1], self.m.r[2] = 0x20000, 0x6DC0
        assert self.work_input(generation + 1) == (0, b"")


def run(model, candidate, candidate_symbols, frozen, frozen_symbols):
    active = lambda hot=False: Fixture(model, candidate, candidate_symbols, hot)
    normal = []
    for image, syms in ((frozen, frozen_symbols), (candidate, candidate_symbols)):
        f = Fixture(model, image, syms)
        assert f.work_input(1)[0] == 1
        assert f.call("async_poll_once", f.session) == (1, b"")
        f.proof()
        assert f.ack() == (1, b"")
        normal.append(f.trace)
    assert normal[0] == normal[1]

    first = active()
    assert first.work_input(1)[0] == 1
    sent = first.proof()
    assert first.cached() == sent
    first.set(TIMER_EVENTS, 2, 2)
    assert first.ack() == (1, b"")
    first.retry(2, 0)
    assert first.ack() == (0, b"") and first.get(0) == 0 and first.get(4) == 1
    assert first.work_input(2)[0] == 1
    assert first.ack() == (0, b"") and first.get(0) == 1  # exact duplicate too early
    next_result = first.proof(2)
    assert next_result != sent and first.cached() == next_result
    assert first.ack() == (1, b"") and first.get(4) == 2  # tokenless stale ACK is indistinguishable

    second = active()
    assert second.work_input(1)[0] == 1
    original = second.proof()
    damaged_first_wire = original[:1] + b"\0" + original[1:64]
    assert len(damaged_first_wire) == 65 and b"\xff\x55" not in damaged_first_wire
    assert second.work_input(2) == (0, b"") and second.get(4) == 1
    assert second.ack(ACK[:2] + bytes((ACK[3], ACK[2])) + ACK[4:]) == (0, b"")
    second.retry(1, 0)
    second.retry(2, 0, original)
    assert second.cached() == original
    assert sum(row[1] == STATUS for row in second.m.trace) == 3
    assert second.get(RETRIED, 1) == 1 and second.get(TIMER_ANCHOR, 2) == 2
    assert second.ack() == (1, b"")
    second.retry(4, 0)
    assert second.ack() == (0, b"")

    for terminal in (1, 2, 3, 4):
        fault = active()
        assert fault.work_input(1)[0] == 1
        frame = fault.proof()
        if terminal == 1:
            fault.retry(2, 0, frame)
            fault.retry(3, 0)
            fault.retry(4, 1)
        elif terminal == 2:
            fault.set(WAIT_TURNS, 0x3FFFE)
            fault.retry(1, 0)
            fault.retry(1, 2)
        elif terminal == 3:
            fault.m.tx_truncate_fixture = True
            fault.retry(2, 3, frame[:64])
            assert fault.m.tx_status_reads == 3
        else:
            fault.set(HOLD, 1, 1)
            fault.retry(2, 4)
        assert fault.cached() == frame
        fault.terminal(terminal)

    hot = active(hot=True)
    assert hot.work_input(1) == (0, b"") and hot.get(0) == 3
    assert all(not 0x41000000 <= addr < 0x41001000 for _, addr, _, _ in hot.trace)
    assert all(row in hot.trace for row in STOP_GATES)

    original_failed = active()
    assert original_failed.work_input(1)[0] == 1
    original_failed.m.ports[READY] = 1
    original_failed.m.tx_truncate_fixture = True
    ok, prefix = original_failed.call("async_poll_once", original_failed.session)
    assert ok == 0 and len(prefix) == 64 and original_failed.get(0) == 3
    assert original_failed.cached() == bytes(186)
    assert original_failed.call("retry_pending") == (0, b"")

    return {"matched_no_retry_mmio": len(normal[0]),
            "matched_no_retry_uart_bytes": sum(row[0] == 1 and row[1] == 0x4F000480 for row in normal[0]),
            "retained_frame_bytes": len(sent), "first_ack_and_second_ack_pass": True,
            "malformed_first_wire_retry_pass": True, "incorrect_reordered_ack_rejected": True,
            "duplicate_while_idle_or_running_rejected": True,
            "exact_stale_ack_in_later_pending_indistinguishable": True,
            "first_send_local_failure_never_retries": True,
            "terminal_reasons_tested": [1, 2, 3, 4], "no_retry_datapath_mmio": True,
            "same_terminal_safety_gate_pair": True, "thermal_guard": True}


def main(workspace):
    outputs = reproduce(workspace)
    metadata = json.loads(outputs[STEM + ".metadata.json"])
    candidate = outputs[STEM + ".bin"]
    frozen = (workspace / HOUR_PATH / "package" / (BASE_STEM + ".bin")).read_bytes()
    for name, digest in EXPECTED["model_sha256"].items():
        pinned(HERE.parent / name, digest)
    model = runpy.run_path(str(MODEL_PATH))
    c_dis = outputs[STEM + ".disasm.txt"].decode()
    c_symbols = symbols(c_dis)
    f_symbols = symbols((workspace / HOUR_PATH / "package" / (BASE_STEM + ".disasm.txt")).read_text())
    runner = c_dis.split("<seam_layout_entry_c>:", 1)[1].split("\n\n", 1)[0]
    positions = [runner.index(name) for name in ("<async_accept_work>", "<async_accept_ack>",
                                                 "<async_poll_once>", "<retry_pending.")]
    assert positions == sorted(positions) and "4f000054" in runner
    print(json.dumps({"image_sha256": metadata["app_sha256"], "modeled_only": True,
                      **run(model, candidate, c_symbols, frozen, f_symbols)}, indent=2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True)
    main(parser.parse_args().workspace)
