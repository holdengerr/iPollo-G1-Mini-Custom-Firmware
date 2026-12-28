"""Build and replay a source-only Timer0/A4 application (offline)."""

from collections import deque
import argparse
import importlib.util
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
EXPERIMENTAL = REPO / "experimental"
BOOT = EXPERIMENTAL / "g22-bootstrap"
STAGED = EXPERIMENTAL / "g22-source-staged/source_async"
SUITE = EXPERIMENTAL / "g22-source-staged/first_staged"
DEFAULT_RV = Path("C:/Espressif/tools/riscv32-esp-elf/esp-14.2.0_20251107/riscv32-esp-elf/bin")
PINS = {
    BOOT / "src/app_entry.S": "277d3df37ba6fd2d0fec22dd76befb450fdc722410504d2cde89587925df8551",
    BOOT / "src/boot_main.c": "40dd665dc2b0470e27c26127294b26271085f50c6dc335bfb49d6d6d3281b2de",
    BOOT / "src/target_io.c": "da8d5a8dd9b882ec1024d5ea27968f3a7b47c8f1dc6448fa4c29e163a78ffdcb",
    BOOT / "src/bootstrap.h": "e73a7b3a35fbbec5b8ec54757923bd17e8e0a815393da4d897fec6f52b674175",
    BOOT / "src/firmware.h": "b1f4b1f13174254783026b0275735b075e6d1c86505fa66918792ed83375be74",
    BOOT / "src/mcu_layout.h": "0fdbd7720829d436e6c2c8269ab19a88bc611b93277e6f406c4ac62a84bee00a",
    BOOT / "src/mcu_io.h": "d1dc5310d57de2a48a8c0d9d4ee958f2edf56370dcb7b44bfeb24480d86972f0",
    BOOT / "src/direct_regs.h": "a7acb587bf43b2c0570c7b766b093d803e2e55c7c99e313e98e04b2a9c299106",
    BOOT / "app.ld": "24501dcebf50bc8cd3833a480ec26fc7a21750ed06c703611bf02b83b38eec07",
    STAGED / "handoff.c": "29320c0831909fe7bc5d17af8d2ddeee763e92989b0120c8fe9fe2481bebc2f4",
    SUITE / "model/cpu.py": "b45870c8f784d45c4a1458da1d2c8021b8743e6aa2960adede774436aa06d19d",
    SUITE / "model/image.py": "2d20eaddccce6f6821fd64aeaa06de05dc458927a189161f4852d9549c401bbe",
    REPO / "experimental/fixtures/custom-mcu-loader-v1.2.1.c": "19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91",
}
OPTIONAL_LOADER_SHA = "edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1"
OPTIONAL_SIDECAR_SHA = "74cce19f8adcc907975ef97534db898034fdcd6d7e9ebf352a513338496a848f"
EXPECTED_APP_SHA = "111248e900de7a16fb6022a91ebb29ba58d2bdde4da9397102b69b973ef81b94"
UART = 0x4F000480
TICK = 0x3DE4
REPORT = 0x4F000208
PENDING = 0x4F000054
ENABLE = 0x4F00002C
ACK = 0x4F000060
MIE = 0x80
TIMER = 0x80000007
UART_CONFIG = [(UART + offset, value) for offset, value in (
    (0x40, 0), (0x20, 3), (0x2C, 0), (4, 5), (8, 6), (12, 3))]
TIMER_CONFIG = [(0x4F000064, 0), (0x4F000068, 0xF), (0x4F000030, 200000),
                (0x4F000038, 20000), (0x4F000040, 4000000), (0x4F000048, 100000000),
                (ACK, 0xF), (ENABLE, 1), (0x4F000058, 0), (TICK, 0),
                (0x4F000024, 0x88CA6BFF), (0x4F000020, 3)]
ENTRY, READY, RX_ACCEPTED, TX_STORES = 0x6AC41001, 0x6AC41002, 0x6AC41003, 0x6AC41004
COMPLETE, NO_TICK, BAD_REQUEST, NO_TX, TRAP = (
    0x6AC41005, 0x6AC41F01, 0x6AC41F02, 0x6AC41F03, 0x4643FF01)
REQUEST = bytes.fromhex("ff550200a4a4c9bc")
REPLY = bytes.fromhex("ff550300a4a4bf08")
FLOOR, TOP = 0x5000, 0x6DC0


def exact_file(path):
    raw = path.read_bytes()
    if sha256(raw).hexdigest() != PINS[path]:
        raise ValueError(f"Input changed: {path.name}")
    return raw


for input_file in PINS:
    exact_file(input_file)
sys.path.insert(0, str(SUITE))
from model.cpu import Machine  # noqa: E402


def rv_tool(name):
    base = Path(os.environ.get("G1_RISCV_TOOL_BIN", DEFAULT_RV))
    local = base / ("riscv32-esp-elf-" + name + (".exe" if os.name == "nt" else ""))
    if local.exists():
        return str(local)
    found = shutil.which("riscv32-esp-elf-" + name)
    if found:
        return found
    raise FileNotFoundError("set G1_RISCV_TOOL_BIN to RV32 toolchain bin directory")


def run(tool, *args, cwd=None):
    return subprocess.check_output([rv_tool(tool), *args],
                                   stderr=subprocess.STDOUT, text=True, timeout=20, cwd=cwd)


def native_check(area, app_image, app_sidecar, loader_bin, loader_sidecar):
    (area / "Mini-G22.bin").write_bytes(app_image)
    (area / "Mini-G22.txt").write_bytes(app_sidecar)

    def linux(path):
        path = Path(path).resolve()
        return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)

    prefix = ["wsl", "-e"] if os.name == "nt" else []
    native_dir = REPO / "src/miner/native"
    exe = area / "native_prepare_check"
    subprocess.run([*prefix, "cc", "-O2", "-I", linux(native_dir),
                    linux(HERE / "native_prepare_check.c"), "-o", linux(exe)],
                   check=True, capture_output=True, text=True, timeout=30)
    out = subprocess.check_output([*prefix, linux(exe), linux(area / "Mini-G22.bin"),
                                   linux(area / "Mini-G22.txt"),
                                   linux(loader_bin), linux(loader_sidecar)],
                                  text=True, timeout=30).strip().split()
    return out


def build(area, preserve_mie):
    area.mkdir(parents=True, exist_ok=True)
    flags = ("-march=rv32i_zicsr", "-mabi=ilp32", "-mno-relax", "-msmall-data-limit=0",
             "-std=c11", "-Os", "-Wall", "-Wextra", "-Werror", "-g0", "-ffreestanding",
             "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-fno-jump-tables",
             "-DSOURCE_A4_POLL_LIMIT=0x04000000u", "-I", BOOT / "src")
    entry = BOOT / "src/app_entry.S"
    target = BOOT / "src/target_io.c"
    exact_file(entry)
    exact_file(target)
    source_main = exact_file(BOOT / "src/boot_main.c")
    assert source_main.count(b"csrw mie, %0") == 1
    assert sha256(source_main.replace(b"csrw mie, %0", b"csrs mie, %0")).hexdigest() == (
        "edf5bfaffe7d72418a6ee2d657379dc0c3536a8526b93049fd3aa7d537e4464f")
    main = source_main.decode("ascii").replace("\r\n", "\n")
    start = "__attribute__((noipa))\nvoid full_boot_main(void)"
    assert main.count(start) == 1
    main = main.split(start)[0]
    main = main.replace('#include "continuous_runtime.h"\n', '')
    selector = "csrw mie, %0"
    assert main.count(selector) == 1
    prior = main.replace(selector, "csrs mie, %0")
    if preserve_mie:
        main = prior
    main += (HERE / "probe_main.inc").read_text(encoding="ascii")
    handoff = exact_file(STAGED / "handoff.c").decode("ascii").replace("\r\n", "\n")
    anchor = "void source_async_handoff(void)"
    assert handoff.count(anchor) == 1
    # Keep the exact source match and transmit helpers. Drop the production
    # follow-on sequence from this test instead of stubbing ASIC callbacks.
    handoff = handoff.split(anchor)[0] + """
bool probe_match_request(void) { return match_a4(); }
bool probe_reply(void) { return acknowledge_a4(); }
"""
    main_path, handoff_path = area / "boot_main.c", area / "handoff.c"
    main_path.write_text(main, encoding="ascii", newline="\n")
    handoff_path.write_text(handoff, encoding="ascii", newline="\n")
    script = area / "app.ld"
    original_script = exact_file(BOOT / "app.ld").decode("ascii")
    assert original_script.count("0x4160") == 1
    script.write_text(original_script.replace("0x4160", "0x5000"), encoding="ascii", newline="\n")
    elf, flat = area / "model.elf", area / "model.text"
    objects = ((entry, "entry.o"), (target, "target.o"),
               (main_path, "main.o"), (handoff_path, "handoff.o"))
    for source, obj in objects:
        run("gcc", *flags, "-c", source, "-o", obj, cwd=area)
    run("gcc", *flags, "-nostdlib", "-static", "-T", script,
        "-Wl,--gc-sections,--no-relax,--build-id=none,-Map=app.map",
        *(obj for _, obj in objects), "-o", "model.elf", cwd=area)
    run("objcopy", "-O", "binary", "-j", ".text", "model.elf", "model.text", cwd=area)
    (area / "app.disasm.txt").write_text(run("objdump", "-d", "model.elf", cwd=area),
                                          encoding="ascii", newline="\n")
    symbols = {parts[2]: int(parts[0], 16)
               for line in run("nm", "-n", elf).splitlines()
               if len(parts := line.split()) == 3}
    assert {"boot_trap", "probe_match_request", "probe_reply", "boot_park"} <= symbols.keys()
    assert not any("regulator" in name or "asic" in name for name in symbols)
    assert symbols["boot_stack_bottom"] == FLOOR and symbols["boot_stack_top"] == TOP
    return SimpleNamespace(code=flat.read_bytes(), symbols=symbols, data=b"", loader_code=b"")


class Bootstrap(Machine):
    def __init__(self, image, *, stale_irq=False, timer=True, packet=REQUEST, tx_ready=True,
                 trap_cause=None):
        super().__init__(image)
        self.csrs = {0x300: 0x0, 0x304: 0x800 if stale_irq else 0x0,
                     0x305: 0x10A0, 0x341: 0, 0x342: 0}
        self.r[2] = 0x1FF50
        self.stack = bytearray(TOP - FLOOR)
        self.lowest_stack = TOP
        self.tick = 0x12345678
        self.setup = UART_CONFIG + TIMER_CONFIG
        self.configured = 0
        self.enabled = 0
        self.status_pending = 0
        self.timer = timer
        self.stale_irq = stale_irq
        self.trap_cause = trap_cause
        self.packet = packet
        self.rx = deque()
        self.tx_ready = tx_ready
        self.markers = []
        self.irq_snapshot = None
        self.returns = 0
        self.after_install = False
        self.first_enable = None
        self.next_timer = None
        self.final_pc = None
        self.fast_forwarded = set()

    def read(self, address, width):
        if FLOOR <= address <= TOP - width:
            self.lowest_stack = min(self.lowest_stack, address)
            return int.from_bytes(self.stack[address-FLOOR:address-FLOOR+width], "little")
        assert address % 4 == 0 and width == 4, (self.pc, address, width)
        if address == TICK:
            value = self.tick
        elif address == PENDING:
            value = self.status_pending
        elif address == ENABLE:
            value = self.enabled
        elif address == UART + 0x14:
            value = (1 if self.rx else 0) | (0x40 if self.tx_ready else 0)
        elif address == UART:
            assert self.rx and READY in self.markers
            value = self.rx.popleft()
        else:
            raise AssertionError(f"Unapproved read {address:#x} at {self.pc:#x}")
        self.mmio.append(("read", address, value))
        return value

    def write(self, address, width, value):
        if FLOOR <= address <= TOP - width:
            self.lowest_stack = min(self.lowest_stack, address)
            self.stack[address-FLOOR:address-FLOOR+width] = value.to_bytes(width, "little")
            return
        assert address % 4 == 0 and width == 4, (self.pc, address, width)
        self.mmio.append(("write", address, value))
        if address == REPORT:
            self.markers.append(value)
            if value == READY:
                self.rx = deque(self.packet)
        elif self.configured < len(self.setup):
            assert (address, value) == self.setup[self.configured]
            self.configured += 1
            if address == ENABLE:
                self.enabled = value
            if address == TICK:
                self.tick = value
        elif address == ACK:
            assert value == 1 and self.status_pending == 1 and self.enabled == 0
            self.status_pending = 0
        elif address == ENABLE:
            assert self.irq_snapshot is not None and value in (0, 1)
            self.enabled = value
        elif address == TICK:
            assert value == self.tick + 1 and self.enabled == 0
            self.tick = value
        elif address == UART:
            assert READY in self.markers and self.tx_ready and value <= 0xFF
            self.bytes.append(value)
        else:
            raise AssertionError(f"Unapproved store {address:#x} at {self.pc:#x}")

    def trap(self, cause):
        assert self.irq_snapshot is None and self.csrs[0x305] == self.image.symbols["boot_trap"]
        self.irq_snapshot = self.r.copy(), self.pc
        self.csrs[0x341], self.csrs[0x342] = self.pc, cause
        self.csrs[0x300] = (self.csrs[0x300] & ~0x88) | ((self.csrs[0x300] & 8) << 4)
        self.pc = self.csrs[0x305]

    def step(self):
        # Accelerate only the final counter iteration of a selected failure
        # branch. The shipped binary still contains the full software bound;
        # these injections test branch/marker behavior, not elapsed duration.
        shortcut = ((0x10394, not self.timer, 8, 0xFFF40413),
                    (0x104EC, len(self.packet) < 8, 18, 0xFFF90913),
                    (0x105A4, not self.tx_ready, 8, 0xFFF40413))
        for pc, active, register, opcode in shortcut:
            if active and self.pc == pc and pc not in self.fast_forwarded:
                assert struct.unpack_from("<I", self.image.code, pc - 0x10000)[0] == opcode
                self.r[register] = 1
                self.fast_forwarded.add(pc)
        active = self.csrs[0x300] & 8
        if active and self.first_enable is None:
            self.first_enable = self.csrs[0x304]
            self.next_timer = self.step_count + 8
            assert self.configured == len(self.setup)
        if active and self.trap_cause is not None:
            cause, self.trap_cause = self.trap_cause, None
            self.trap(cause)
        elif active and self.stale_irq and self.csrs[0x304] & 0x800:
            self.trap(0x8000000B)
        elif active and self.timer and self.csrs[0x304] & MIE and self.step_count >= self.next_timer:
            self.status_pending = 1
            self.next_timer = self.step_count + 256
            self.trap(TIMER)
        instruction = struct.unpack_from("<I", self.image.code, self.pc - 0x10000)[0]
        if instruction == 0x30200073:
            # Fixture-injected standard entry/return effects only. This model does
            # not assert how the G22 dispatches physical interrupt sources.
            assert self.irq_snapshot == (self.r, self.csrs[0x341])
            assert self.status_pending == 0 and self.enabled == 1
            self.csrs[0x300] = ((self.csrs[0x300] & ~8) |
                                ((self.csrs[0x300] & 0x80) >> 4) | 0x80)
            self.pc = self.csrs[0x341]
            self.irq_snapshot = None
            self.returns += 1
            self.step_count += 1
        else:
            super().step()
        if self.r[2] == TOP:
            self.after_install = True
        if self.after_install:
            assert FLOOR <= self.r[2] <= TOP, (self.pc, self.r[2])
            self.lowest_stack = min(self.lowest_stack, self.r[2])

    def outcome(self):
        for _ in range(9000):
            prior = self.pc
            self.step()
            if self.pc == prior:
                self.final_pc = self.pc
                break
        else:
            raise AssertionError("model did not reach park within instruction budget")
        assert self.markers and self.markers[0] == ENTRY
        return self.markers[-1]


def verified(image, terminal, **scenario):
    probe = Bootstrap(image, **scenario)
    actual = probe.outcome()
    assert actual == terminal, (scenario, probe.markers, probe.step_count)
    if terminal != TRAP:
        assert probe.csrs[0x300] & 8 == 0 and probe.csrs[0x304] == 0
        assert probe.final_pc == image.symbols["boot_park"]
    assert bytes(probe.bytes) == (REPLY if terminal == COMPLETE else b"")
    expected_markers = {
        COMPLETE: [ENTRY, READY, RX_ACCEPTED, TX_STORES, COMPLETE],
        NO_TICK: [ENTRY, NO_TICK],
        BAD_REQUEST: [ENTRY, READY, BAD_REQUEST],
        NO_TX: [ENTRY, READY, RX_ACCEPTED, NO_TX],
        TRAP: [ENTRY, TRAP],
    }
    assert probe.markers == expected_markers[terminal], (scenario, probe.markers)
    return {"terminal": hex(actual), "mie_first_enabled": hex(probe.first_enable),
            "tick_returns": probe.returns, "lowest_sp": hex(probe.lowest_stack),
            "uart_tx_hex": bytes(probe.bytes).hex(),
            "markers": [f"0x{word:08x}" for word in probe.markers],
            "mmio_count": len(probe.mmio)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--loader-bin", type=Path,
                        help="optional external verified stock Mini loader for format mock")
    parser.add_argument("--loader-sidecar", type=Path,
                        help="sidecar for --loader-bin (never packaged)")
    args = parser.parse_args()
    if bool(args.loader_bin) != bool(args.loader_sidecar):
        parser.error("--loader-bin and --loader-sidecar must be supplied together")
    stock = loader_sidecar = None
    boundary = {0x1000: 0x0140006F, 0x101C: 0x30529073, 0x1024: 0xF5010113,
                0x14BE: 0x00E7A023, 0x14C2: 0x000102B7, 0x14CA: 0x00028067}
    if args.loader_bin:
        stock = args.loader_bin.read_bytes()
        loader_sidecar = args.loader_sidecar.read_bytes()
        assert sha256(stock).hexdigest() == OPTIONAL_LOADER_SHA
        assert sha256(loader_sidecar).hexdigest() == OPTIONAL_SIDECAR_SHA
        for pc, expected in boundary.items():
            assert struct.unpack_from("<I", stock, pc - 0x1000)[0] == expected
    with tempfile.TemporaryDirectory(prefix="g22-source-timer-a4-") as temporary:
        area = Path(temporary)
        inherited = build(area / "inherited", preserve_mie=True)
        owned = build(area / "owned", preserve_mie=False)
        rebuilt = build(area / "repeat", preserve_mie=False)
        assert (owned.code, owned.symbols) == (rebuilt.code, rebuilt.symbols)
        assert inherited.symbols == owned.symbols
        diff = [i for i, (a, b) in enumerate(zip(inherited.code, owned.code)) if a != b]
        assert len(inherited.code) == len(owned.code) and len(diff) == 1
        csr_offset = diff[0] // 4 * 4
        prior, fixed = (struct.unpack_from("<I", image.code, csr_offset)[0]
                        for image in (inherited, owned))
        assert prior ^ fixed == 0x3000 and prior >> 20 == fixed >> 20 == 0x304
        report = {
            "offline_only": True,
            "source_boot_main_sha256": PINS[BOOT / "src/boot_main.c"],
            "temporary_stock_loader_dependency": True,
            "optional_stock_loader_sha256": OPTIONAL_LOADER_SHA,
            "optional_stock_loader_sidecar_sha256": OPTIONAL_SIDECAR_SHA,
            "single_csr_change": {"pc": hex(0x10000 + csr_offset),
                                  "inherit_word": f"0x{prior:08x}", "replace_word": f"0x{fixed:08x}"},
            "original_mask_with_stale_irq": verified(inherited, TRAP, stale_irq=True),
            "owned_mask_with_stale_irq": verified(owned, COMPLETE, stale_irq=True),
            "zero_prior_mask": verified(owned, COMPLETE),
            "timer_counter_exit": verified(owned, NO_TICK, timer=False),
            "rx_counter_exit": verified(owned, BAD_REQUEST, packet=REQUEST[:4]),
            "wrong_request": verified(owned, BAD_REQUEST, packet=b"\xff\x00"),
            "trailing_request_byte": verified(owned, BAD_REQUEST, packet=REQUEST + b"\x00"),
            "tx_counter_exit": verified(owned, NO_TX, tx_ready=False),
            "synchronous_exception_at_enable": verified(owned, TRAP, trap_cause=5),
        }
        code = owned.code
        assert len(code) % 4 == 0 and len(code) <= 0xf000
        app_data = bytes.fromhex("e219b041")
        app_image = app_data.ljust(0xd000, b"\x00") + code
        assert sha256(app_image).hexdigest() == EXPECTED_APP_SHA
        sidecar = (f"0x00010000\n0x{0x10000 + len(code):08x}\n"
                   "0x00003000\n0x00003004\n").encode("ascii")
        crc_spec = importlib.util.spec_from_file_location("g22_boot_build", BOOT / "build.py")
        crc_module = importlib.util.module_from_spec(crc_spec)
        crc_spec.loader.exec_module(crc_module)
        crc = crc_module.crc_loaded_words
        quartet = [crc(code), crc(app_data)]
        if stock is not None:
            loader_code_end = int(loader_sidecar.splitlines()[1], 16)
            loader_data_start = int(loader_sidecar.splitlines()[2], 16)
            loader_data_end = int(loader_sidecar.splitlines()[3], 16)
            assert loader_code_end == 0x1ec4 and loader_data_start == 0x1f000
            assert len(stock) == 0x1e000 + loader_data_end - loader_data_start
            quartet += [crc(stock[:loader_code_end - 0x1000]), crc(stock[0x1e000:])]
        assert not set((ENTRY, READY, RX_ACCEPTED, TX_STORES, COMPLETE, NO_TICK,
                        BAD_REQUEST, NO_TX, TRAP)) & set(quartet)
        native_words = None
        if stock is not None:
            native = native_check(area, app_image, sidecar, args.loader_bin, args.loader_sidecar)
            assert native[:4] == [f"{x:08x}" for x in quartet], native
            assert int(native[4]) == len(code) // 4 + 1 + (loader_code_end - 0x1000) // 4 + (
                loader_data_end - loader_data_start) // 4
            native_words = int(native[4])
            report["stock_boundary_words"] = {hex(pc): hex(value) for pc, value in boundary.items()}
        report.update({"app_code_bytes": len(code), "app_image_bytes": len(app_image),
                       "app_code_end": hex(0x10000 + len(code)),
                       "app_image_sha256": sha256(app_image).hexdigest(),
                       "word_crc": [f"0x{x:08x}" for x in quartet],
                       "native_mock_transfer_words": native_words})
        package = HERE / "package"
        package.mkdir(exist_ok=True)
        files = {
            "Mini-G22.bin": app_image,
            "Mini-G22.txt": sidecar,
            "app.code": code,
            "app.elf": (area / "owned/model.elf").read_bytes(),
            "app.map": (area / "owned/app.map").read_bytes(),
            "app.disasm.txt": (area / "owned/app.disasm.txt").read_bytes(),
            "boot_main.generated.c": (area / "owned/boot_main.c").read_bytes(),
            "handoff.generated.c": (area / "owned/handoff.c").read_bytes(),
            "app.ld": (area / "owned/app.ld").read_bytes(),
            "validation.json": (json.dumps(report, indent=2) + "\n").encode("ascii"),
        }
        for name, body in files.items():
            (package / name).write_bytes(body)
        (package / "SHA256SUMS").write_text(
            "".join(f"{sha256(body).hexdigest()}  {name}\n" for name, body in sorted(files.items())),
            encoding="ascii", newline="\n")
    print(json.dumps(report, indent=2))


if __name__ == "__main__":
    main()
