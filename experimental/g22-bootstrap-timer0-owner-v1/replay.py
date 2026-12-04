"""Verify the isolated Timer0 profile against the full linked bootstrap."""

from hashlib import sha256
import json
from pathlib import Path
import runpy
import shutil
import struct
import sys
import tempfile
from types import SimpleNamespace

from timer0_source import BEFORE, AFTER, owned_source

HERE = Path(__file__).resolve().parent
BOOT = HERE.parent / "g22-bootstrap"
STAGED = HERE.parent / "g22-source-staged/first_staged"
sys.path.insert(0, str(STAGED))
from model.cpu import Machine  # noqa: E402

TICK, PENDING, ENABLE, ACK = 0x3DE4, 0x4F000054, 0x4F00002C, 0x4F000060
SLOT, TOP, FLOOR = 0x4F000208, 0x6DC0, 0x4160
TRAP_FAIL = 0x4643FF01
GLOBAL_MIE, TIMER_MIE, FOREIGN_MIE = 8, 0x80, 0x800
SETUP = [(SLOT, 0x46430001), (0x4F0004C0, 0), (0x4F0004A0, 3), (0x4F0004AC, 0),
         (0x4F000484, 5), (0x4F000488, 6), (0x4F00048C, 3),
         (0x4F000064, 0), (0x4F000068, 0xF), (0x4F000030, 200000),
         (0x4F000038, 20000), (0x4F000040, 4000000), (0x4F000048, 100000000),
         (ACK, 0xF), (ENABLE, 1), (0x4F000058, 0), (TICK, 0),
         (0x4F000024, 0x88CA6BFF), (0x4F000020, 3)]
TIMER_TRACE = [("read", PENDING, 1), ("read", ENABLE, 1), ("write", ENABLE, 0),
               ("write", ACK, 1), ("read", TICK, 0), ("write", TICK, 1),
               ("read", ENABLE, 0), ("write", ENABLE, 1)]


def build(folder, source):
    folder.mkdir()
    src = folder / "src"
    shutil.copytree(BOOT / "src", src)
    (src / "boot_main.c").write_bytes(source)
    build = runpy.run_path(str(BOOT / "build.py"))["compile_app"]
    build.__globals__.update(SRC=src, OUT=folder)
    build(False)
    command, tool = build.__globals__["run"], build.__globals__["tool"]
    stem = folder / "source-app-bootstrap-held"
    symbols = {parts[2]: int(parts[0], 16)
               for line in command(tool("nm"), "-n", stem.with_suffix(".elf")).splitlines()
               if len(parts := line.split()) == 3}
    return SimpleNamespace(code=stem.with_suffix(".bin").read_bytes(), symbols=symbols,
                           data=b"", loader_code=b"")


class InterruptFixture(Machine):
    def __init__(self, image, inherited_mie):
        super().__init__(image)
        self.csrs = {0x300: GLOBAL_MIE, 0x304: inherited_mie,
                     0x305: 0x10A0, 0x341: 0, 0x342: 0}
        self.r[2] = 0x1FF50
        self.stack = bytearray(TOP - FLOOR)
        self.mmio_state = {TICK: 19, PENDING: 0, ENABLE: 0}
        self.configured = 0
        self.stack_installed = False
        self.lowest_stack = TOP

    def read(self, address, width):
        if FLOOR <= address <= TOP - width and address % width == 0:
            return int.from_bytes(self.stack[address-FLOOR:address-FLOOR+width], "little")
        assert width == 4 and address in self.mmio_state, (self.pc, address, width)
        value = self.mmio_state[address]
        self.mmio.append(("read", address, value))
        return value

    def write(self, address, width, value):
        if FLOOR <= address <= TOP - width and address % width == 0:
            self.stack[address-FLOOR:address-FLOOR+width] = value.to_bytes(width, "little")
            return
        assert width == 4, (self.pc, address, width)
        if self.configured < len(SETUP):
            assert (address, value) == SETUP[self.configured]
            self.configured += 1
        elif address == ACK:
            assert value == 1 and self.mmio_state[PENDING] == 1
            self.mmio_state[PENDING] = 0
        elif address == SLOT:
            assert value == TRAP_FAIL
        else:
            assert address in (ENABLE, TICK), (self.pc, address, value)
        if address in self.mmio_state:
            self.mmio_state[address] = value
        self.mmio.append(("write", address, value))

    def step(self):
        super().step()
        self.stack_installed |= self.r[2] == TOP
        if self.stack_installed:
            assert FLOOR <= self.r[2] <= TOP
            self.lowest_stack = min(self.lowest_stack, self.r[2])

    def before_first_interrupt(self):
        self.step()
        assert not self.csrs[0x300] & GLOBAL_MIE
        for _ in range(1000):
            if self.csrs[0x300] & GLOBAL_MIE:
                assert self.configured == len(SETUP)
                assert self.csrs[0x305] == self.image.symbols["boot_trap"]
                return
            self.step()
        raise AssertionError("Bootstrap did not enable interrupts within the fixture budget")

    def interrupt(self, cause, pending):
        assert self.csrs[0x300] & GLOBAL_MIE
        interrupted_pc, saved = self.pc, self.r.copy()
        self.mmio_state[PENDING] = pending
        self.csrs[0x341], self.csrs[0x342] = self.pc, cause
        self.csrs[0x300] = (self.csrs[0x300] & ~0x88) | 0x80
        self.pc = self.csrs[0x305]
        for _ in range(160):
            word = struct.unpack_from("<I", self.image.code, self.pc - 0x10000)[0]
            if word == 0x30200073:
                assert self.r == saved and self.csrs[0x341] == interrupted_pc
                self.pc = self.csrs[0x341]
                self.csrs[0x300] |= GLOBAL_MIE
                return "returned"
            prior = self.pc
            self.step()
            if self.pc == prior:
                assert self.mmio[-1] == ("write", SLOT, TRAP_FAIL)
                return "trap_fail"
        raise AssertionError("Injected trap did not return or park")


def fixture(image, mask, cause):
    machine = InterruptFixture(image, mask)
    machine.before_first_interrupt()
    enabled_mask = machine.csrs[0x304]
    # Selector chooses an enabled modeled source, or injects a synchronous
    # exception explicitly. No model behavior here claims actual G22 priority.
    if cause == "foreign_if_enabled" and enabled_mask & FOREIGN_MIE:
        outcome = machine.interrupt(0x8000000B, 0)
    elif cause == "sync":
        outcome = machine.interrupt(5, 0)
    else:
        assert enabled_mask & TIMER_MIE
        outcome = machine.interrupt(0x80000007, 1)
        assert outcome == "returned"
        assert machine.mmio[len(SETUP):] == TIMER_TRACE
        assert machine.mmio_state[TICK] == 1 and machine.mmio_state[PENDING] == 0
    return enabled_mask, outcome, machine.lowest_stack


def main():
    source = (BOOT / "src/boot_main.c").read_bytes()
    changed = owned_source(source)
    assert changed.replace(AFTER, BEFORE) == source
    try:
        owned_source(source + b"\n")
    except ValueError:
        pass
    else:
        raise AssertionError("Changed baseline source accepted")
    with tempfile.TemporaryDirectory(prefix="g22-bootstrap-timer0-owner-") as directory:
        folder = Path(directory)
        original = build(folder / "frozen", source)
        exact = build(folder / "timer0-owner-v1", changed)
        repeat = build(folder / "repeat", changed)
    assert (exact.code, exact.symbols) == (repeat.code, repeat.symbols)
    assert sha256(original.code).hexdigest() == "ab622855b0a1da6eeea0672f15f714b51af18a8c35ebcf7261d353c6921c8b99"
    assert sha256(exact.code).hexdigest() == "70e6937bf2a7d4ec5aff626e23d0dc9333de2d50d2b71cec1d5bf80e352386e2"
    assert len(original.code) == len(exact.code) and original.symbols == exact.symbols
    locations = [offset for offset in range(0, len(exact.code), 4)
                 if original.code[offset:offset+4] != exact.code[offset:offset+4]]
    assert len(locations) == 1
    offset = locations[0]
    a, b = (struct.unpack_from("<I", app.code, offset)[0] for app in (original, exact))
    assert a ^ b == 0x3000 and a >> 20 == b >> 20 == 0x304
    cases = (
        ("frozen_dirty_mask", original, FOREIGN_MIE, "foreign_if_enabled", 0x880, "trap_fail"),
        ("owned_dirty_mask", exact, FOREIGN_MIE, "foreign_if_enabled", 0x80, "returned"),
        ("owned_clean_mask", exact, 0, "timer", 0x80, "returned"),
        ("owned_sync_trap", exact, FOREIGN_MIE, "sync", 0x80, "trap_fail"),
    )
    results = {}
    for name, app, inherited, cause, expected_mie, expected_result in cases:
        mask, result, lowest = fixture(app, inherited, cause)
        assert (mask, result) == (expected_mie, expected_result)
        results[name] = {"mie": f"0x{mask:x}", "result": result, "lowest_stack": f"0x{lowest:x}"}
    print(json.dumps({"changed_pc": f"0x{0x10000+offset:x}", "frozen_instruction": f"0x{a:08x}",
                      "owned_instruction": f"0x{b:08x}", "app_sha256": sha256(exact.code).hexdigest(),
                      "cases": results}, indent=2))


if __name__ == "__main__":
    main()
