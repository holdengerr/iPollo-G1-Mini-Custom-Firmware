"""Run exact baseline/candidate callback seams against identical RAM and MMIO fixtures."""

from hashlib import sha256
import json
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
from capstone import CS_ARCH_RISCV, CS_MODE_RISCV32, CS_MODE_RISCVC, Cs

EXPERIMENTAL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(EXPERIMENTAL / "g22-source-staged/first_staged"))
from model import cpu

RET, STACK, SESSION, WORK = 0x20000, 0x6dc0, 0x4300, 0x4900
STACK_BOTTOM = 0x5000
GATE_CONTROL_PAIR = [(1, 0x40000100, 4, 0x10001), (1, 0x40000118, 4, 0x10001)]
UART = 0x4f000480
WINDOWS = ((0x40000000, 0x40001000), (0x41000000, 0x41001000),
           (0x41200000, 0x41201000), (0x4f000000, 0x4f001000))
MASK = 0xffffffff
REGS = ("zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3", "a4", "a5",
        "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6")
DECODER = Cs(CS_ARCH_RISCV, CS_MODE_RISCV32 | CS_MODE_RISCVC)
DECODER.detail = True


def require(condition, message):
    if not condition:
        raise ValueError(message)


class Replay(cpu.Machine):
    def __init__(self, blob, samples, baseline=0, trims=(0, 0, 0, 0), overrides=None, thermal_hold=False):
        super().__init__(SimpleNamespace(code=b"", data=b"", loader_code=b"", symbols={}))
        self.blob = blob
        self.ram = bytearray(0x9000)
        self.ram[0x3000:0x3de4] = blob[:0xde4]
        self.ram[0x6fe0:0x6fe4] = struct.pack("<I", baseline & MASK)
        self.ram[0x6fe8:0x6fec] = bytes(trims)
        self.ram[SESSION + 0x348] = int(thermal_hold)
        self.ram[WORK:WORK + 260] = bytes((x * 7 + 3) & 0xff for x in range(260))
        self.r[1], self.r[2] = RET, STACK
        self.r[10], self.r[11] = SESSION, WORK
        self.saved = {reg: 0x10203040 + reg for reg in (8, 9, *range(18, 28))}
        for reg, value in self.saved.items():
            self.r[reg] = value
        self.ports = {0x41200010: samples[0], 0x41200030: samples[1], UART + 0x14: 0x40,
                      0x41000084: 0, 0x41000030: 1234}
        self.trace = []
        self.fetched = set()
        self.sample_words = []
        self.overrides = overrides or {}
        self.low = STACK

    def observe(self, address, width, write=None):
        require(width == 4 and any(lo <= address < hi for lo, hi in WINDOWS),
                f"unexpected physical access at {self.pc:#x}: {address:#x} width {width}")
        value = self.ports.get(address, 0) if write is None else write
        self.trace.append((int(write is not None), address, width, value))
        if write is not None:
            self.ports[address] = write
        return value

    def read(self, address, width):
        if 0x1000 <= address < len(self.ram) - width + 1:
            if 0x5000 <= address <= STACK:
                self.low = min(self.low, address)
            return int.from_bytes(self.ram[address:address + width], "little")
        require(not 0x10000 <= address < 0x1f000,
                f"unqualified executable-region load at {self.pc:#x}: {address:#x}")
        return self.observe(address, width)

    def write(self, address, width, value):
        if 0x1000 <= address < len(self.ram) - width + 1:
            if 0x5000 <= address <= STACK:
                self.low = min(self.low, address)
            self.ram[address:address + width] = value.to_bytes(width, "little")
        else:
            self.observe(address, width, value)

    def compressed(self, word, pc):
        instruction, = DECODER.disasm(struct.pack("<H", word), pc)
        args = instruction.operands
        op = instruction.mnemonic
        finish = pc + 2
        destination = None
        value = None
        reg = lambda index: REGS.index(instruction.reg_name(args[index].reg))
        x = lambda index: self.r[reg(index)]
        if op in {"c.jr", "c.jalr"}:
            finish = x(0) & ~1
            if op == "c.jalr":
                destination, value = 1, pc + 2
        elif op in {"c.j", "c.jal"}:
            finish = pc + args[0].imm
            if op == "c.jal":
                destination, value = 1, pc + 2
        elif op in {"c.beqz", "c.bnez"}:
            if (x(0) == 0) == (op == "c.beqz"):
                finish = pc + args[1].imm
        elif op in {"c.li", "c.lui", "c.addi", "c.addi16sp", "c.addi4spn",
                    "c.slli", "c.srai", "c.srli", "c.andi"}:
            destination = reg(0)
            n = args[-1].imm
            source = self.r[2] if op == "c.addi4spn" else x(0)
            value = {"c.li": lambda: n, "c.lui": lambda: n << 12, "c.addi": lambda: source + n,
                     "c.addi16sp": lambda: source + n, "c.addi4spn": lambda: source + n,
                     "c.slli": lambda: source << n, "c.srai": lambda: cpu.sext(source, 32) >> n,
                     "c.srli": lambda: source >> n, "c.andi": lambda: source & n}[op]()
        elif op in {"c.mv", "c.add", "c.sub", "c.xor", "c.or", "c.and"}:
            destination = reg(0)
            a, b = x(0), x(1)
            value = {"c.mv": b, "c.add": a + b, "c.sub": a - b, "c.xor": a ^ b,
                     "c.or": a | b, "c.and": a & b}[op]
        elif op in {"c.lw", "c.lwsp", "c.sw", "c.swsp"}:
            address = x(2) + args[1].imm
            if op.startswith("c.l"):
                destination, value = reg(0), self.read(address, 4)
            else:
                self.write(address, 4, x(0))
        elif op != "c.nop":
            raise ValueError(f"unmodeled {op} at {pc:#x}: {word:04x}")
        if destination:
            self.r[destination] = value & MASK
        self.pc = finish & MASK
        self.step_count += 1

    def step(self):
        pc = self.pc
        self.fetched.add(pc)
        if pc in (0x18388, 0x1841c):
            self.sample_words.append(self.r[10])
            if pc in self.overrides:
                self.r[10] = self.overrides[pc]
        offset = pc - 0x3000
        require(0x10000 <= pc < 0x3000 + len(self.blob), f"PC left executable span: {pc:#x}")
        half = struct.unpack_from("<H", self.blob, offset)[0]
        if half & 3 != 3:
            self.compressed(half, pc)
            return
        word = struct.unpack_from("<I", self.blob, offset)[0]
        if word & 0xfe00007f == 0x02000033:
            # MUL/MULH/MULHSU/MULHU in the original software-float routines.
            a = self.r[(word >> 15) & 31]
            b = self.r[(word >> 20) & 31]
            funct = (word >> 12) & 7
            require(funct <= 3, f"unmodeled M at {pc:#x}: {word:08x}")
            if funct in (1, 2):
                a = cpu.sext(a, 32)
            if funct == 1:
                b = cpu.sext(b, 32)
            result = a * b
            dest = (word >> 7) & 31
            if dest:
                self.r[dest] = (result if funct == 0 else result >> 32) & MASK
            self.pc += 4
            self.step_count += 1
            return
        # Feed the identical instruction at the same architectural PC, even
        # for a stock 32-bit opcode at a halfword boundary.
        self.image.code = struct.pack("<I", word)
        saved = cpu.APP_START
        cpu.APP_START = pc
        try:
            super().step()
        except ValueError as error:
            raise ValueError(f"RV32 at {pc:#x}: {word:08x}: {error}") from error
        finally:
            cpu.APP_START = saved

    def execute(self, start):
        self.pc = start
        while self.pc != RET:
            require(self.step_count < 100000, f"instruction budget exceeded at {self.pc:#x}")
            require(STACK_BOTTOM <= self.r[2] <= STACK, f"SP outside reservation before {self.pc:#x}: {self.r[2]:#x}")
            pc = self.pc
            self.step()
            require(STACK_BOTTOM <= self.r[2] <= STACK, f"SP outside reservation after {pc:#x}: {self.r[2]:#x}")
        require(self.r[2] == STACK and self.r[0] == 0 and all(self.r[reg] == value for reg, value in self.saved.items()),
                "callee violated the stack or saved-register ABI")
        return self


def verify_transient_stack_underflow_rejected(image):
    start = 0x17ecc
    offset = start - 0x3000
    synth = bytearray(image)
    # A transient SP decrement with no memory access, then restoration and return.
    struct.pack_into("<III", synth, offset, 0xff010113, 0x01010113, 0x00008067)
    model = Replay(bytes(synth), (820, 820))
    model.r[2] = STACK_BOTTOM
    try:
        model.execute(start)
    except ValueError as error:
        require(str(error) == "SP outside reservation after 0x17ecc: 0x4ff0",
                f"wrong error for transient SP underflow: {error}")
    else:
        raise ValueError("model accepted an SP underflow that restored SP before return")


def compare(baseline, candidate, symbols):
    verify_transient_stack_underflow_rejected(baseline)
    scenarios = {
        "stage-good": (0x183e8, (820, 820), (), False),
        "stage-invalid-bcd": (0x183e8, (820, 820), ((0x1841c, 0x15fa),), False),
        "thermal-normal": (0x18334, (820, 820), (), False),
        "thermal-high": (0x18334, (820, 1000), (), False),
        "thermal-exact-trip": (0x18334, (820, 820), ((0x18388, 0x1951),), False),
        "thermal-exact-clear-boundary": (0x18334, (820, 820), ((0x18388, 0x1650),), True),
        "thermal-below-clear-boundary": (0x18334, (820, 820), ((0x18388, 0x1649),), True),
        "thermal-invalid-bcd": (0x18334, (820, 820), ((0x18388, 0x15fa),), False),
        "gate-only": (0x17ecc, (820, 820), (), False),
    }
    report = {}
    for name, (start, samples, override, held) in scenarios.items():
        left, right = [Replay(blob, samples, overrides=dict(override), thermal_hold=held).execute(start)
                       for blob in (baseline, candidate)]
        require(left.trace == right.trace and left.sample_words == right.sample_words,
                f"{name}: stock/candidate read, store or BCD trace changed: {left.trace!r} / {right.trace!r}")
        require((name == "gate-only" or left.r[10] == right.r[10]) and
                left.ram[SESSION:SESSION + 0x364] == right.ram[SESSION:SESSION + 0x364],
                f"{name}: stock/candidate outcome or state changed")
        expected_gate_control = name in {"stage-invalid-bcd", "thermal-high", "thermal-exact-trip",
                                         "thermal-invalid-bcd", "gate-only"}
        require((right.trace[-2:] == GATE_CONTROL_PAIR) == expected_gate_control,
                f"{name}: gate-control transition differs: {right.trace!r}")
        if name.startswith("thermal"):
            passing = name in {"thermal-normal", "thermal-below-clear-boundary"}
            require(right.r[10] == int(passing), f"{name}: heat/hold decision differs")
        if name.startswith("stage"):
            passing = name == "stage-good"
            require((1, 0x41000000, 4, 1) in right.trace if passing else all(
                    address != 0x41000000 for _, address, _, _ in right.trace), f"{name}: RUN decision differs")
            require(right.r[10] == int(passing), f"{name}: stage result differs")
        expected_symbols = []
        if name.startswith("stage"):
            expected_symbols.append("g1_sample_sensor0_bcd")
        if name.startswith("thermal"):
            expected_symbols.append("g1_sample_sensor1_bcd")
        if expected_gate_control:
            expected_symbols.append("g1_set_clock_control_words")
        require(all(symbols[name] in right.fetched for name in expected_symbols), "substitute callback not executed")
        require(not {0x16070, 0x164c4, 0x16674} & right.fetched, "candidate fell into a stock callback")
        require(right.low >= STACK_BOTTOM, "candidate callback stack exceeds reserved range")
        report[name] = {"matched_mmio_events": len(right.trace), "raw_sensor_words": [hex(x) for x in right.sample_words],
                        "stock_instructions": left.step_count, "candidate_instructions": right.step_count,
                        "candidate_stack_low": hex(right.low), "gate_pair_observed": expected_gate_control,
                        "trace_sha256": sha256(json.dumps(right.trace, separators=(",", ":")).encode()).hexdigest()}
    for channel, pc in enumerate((0x164c4, 0x16674)):
        fresh_symbol = symbols[f"g1_sample_sensor{channel}_bcd"]
        controls = []
        for adc, shared_baseline, trims in (((0, 0), 0, (0, 0, 0, 0)),
                                            ((512, 733), 9, (2, 5, 7, 1)),
                                            ((1023, 1001), 20, (0, 0, 0, 0)),
                                            ((820, 850), 123, (4, 4, 20, 16))):
            left = Replay(baseline, adc, shared_baseline, trims).execute(pc)
            right = Replay(candidate, adc, shared_baseline, trims).execute(fresh_symbol)
            require(left.trace == right.trace and left.r[10] == right.r[10],
                    f"sensor{channel}: calibration fixture differs")
            controls.append({"input_raw": adc[channel], "shared_baseline": shared_baseline, "trims": trims,
                             "packed_bcd": f"{right.r[10]:04x}", "matched_mmio_events": len(right.trace)})
        report[f"sensor{channel}_controls"] = controls
    return report
