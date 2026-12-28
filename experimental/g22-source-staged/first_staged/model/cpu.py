"""Strict RV32I/Zicsr fixture runner derived from the standalone smoke model."""

import struct

from .image import (
    APP_START, DATA_START, LOADER_START, MASK, STACK_START, STACK_TOP, expect,
)

TX = 0x4F000180
STATUS = 0x4F000194
APP_COUNT = 0x4F000214
LOADER_COUNT = 0x4F000218
APP_DATA_CRC = 0x4F000204
LOADER_CODE_CRC = 0x4F000208
PORT_CONFIG = (
    (0x4F0001C0, 0x2A), (0x4F0001A0, 4), (0x4F0001AC, 0),
    (0x4F000184, 5), (0x4F000188, 6), (0x4F00018C, 3),
)
CAPTURE_LIMIT = 0x20000
PARK_WORD = bytes.fromhex("6f000000")


def sext(value, width):
    sign = 1 << (width - 1)
    return (value ^ sign) - sign


class FixtureInterrupted(Exception):
    """A model stopped externally before a transaction could return."""


class Machine:
    def __init__(self, image, *, fixture=None, ready_after=2, stop_uart_after=None):
        self.r = [0] * 32
        self.pc = APP_START
        self.image = image
        self.stack = bytearray(STACK_TOP - STACK_START)
        self.lowest_stack = STACK_TOP
        self.csrs = {0x300: MASK, 0x304: MASK, 0x305: 0}
        self.counts = {
            APP_COUNT: len(image.data) // 4,
            LOADER_COUNT: len(image.loader_code) // 4,
        }
        self.ready_after = ready_after
        self.stop_uart_after = stop_uart_after
        self.current_polls = 0
        self.uart_setup = 0
        self.mmio = []
        self.bytes = bytearray()
        self.step_count = 0
        self.checksum_writes = {}
        self.fixture = fixture
        self.fixture_entry = image.symbols.get("g1diag_fixture_xfer")

    def read(self, address, width):
        expect(address % width == 0, f"unaligned read {address:#x}")
        for base, buf in (
            (LOADER_START, self.image.loader_code), (DATA_START, self.image.data),
            (STACK_START, self.stack), (APP_START, self.image.code),
        ):
            offset = address - base
            if 0 <= offset and offset + width <= len(buf):
                if base == STACK_START:
                    self.lowest_stack = min(self.lowest_stack, address)
                return int.from_bytes(buf[offset:offset + width], "little")
        expect(width == 4, f"nonword MMIO read at {address:#x}")
        if address in self.counts:
            value = self.counts[address]
        elif address == STATUS:
            self.current_polls += 1
            ready = self.ready_after is not None and self.current_polls > self.ready_after
            within_capture = self.stop_uart_after is None or len(self.bytes) < self.stop_uart_after
            value = 0x40 if ready and within_capture else 0
        else:
            raise ValueError(f"unapproved physical MMIO read at {address:#x}")
        self.mmio.append(("read", address, value))
        return value

    def write(self, address, width, value):
        expect(address % width == 0, f"unaligned write {address:#x}")
        if STACK_START <= address and address + width <= STACK_TOP:
            offset = address - STACK_START
            self.lowest_stack = min(self.lowest_stack, address)
            self.stack[offset:offset + width] = value.to_bytes(width, "little")
            return
        expect(width == 4, f"nonword MMIO write at {address:#x}")
        if address in (APP_DATA_CRC, LOADER_CODE_CRC):
            expect(address not in self.checksum_writes, "checksum was published twice")
            self.checksum_writes[address] = value
        elif address == TX:
            expect(self.uart_setup == len(PORT_CONFIG) and self.mmio[-1] == ("read", STATUS, 0x40),
                   "FIFO write without configured, ready UART")
            expect(value == 0x0A or 0x20 <= value <= 0x7E, "binary or non-ASCII UART output")
            expect(len(self.bytes) < CAPTURE_LIMIT, "capture budget exhausted before park")
            self.current_polls = 0
            self.bytes.append(value)
        else:
            expect(self.uart_setup < len(PORT_CONFIG) and (address, value) == PORT_CONFIG[self.uart_setup],
                   f"unapproved physical MMIO write {address:#x}={value:#x}")
            self.uart_setup += 1
        self.mmio.append(("write", address, value))

    def _fixture_step(self):
        expect(self.uart_setup == len(PORT_CONFIG) and len(self.checksum_writes) == 2,
               "fixture invoked before controller setup")
        a0, a1, a2, a3 = self.r[10:14]
        status, value = self.fixture.transfer(a0, a1, a2, a3)
        self.r[10], self.r[11] = status, value
        self.pc = self.r[1]
        self.step_count += 1

    def step(self):
        if self.fixture is not None and self.pc == self.fixture_entry:
            self._fixture_step()
            return
        pos = self.pc - APP_START
        code = self.image.code
        expect(pos % 4 == 0 and 0 <= pos <= len(code) - 4, f"illegal PC {self.pc:#x}")
        (insn,) = struct.unpack_from("<I", code, pos)
        op = insn & 0x7F
        rd, funct = (insn >> 7) & 31, (insn >> 12) & 7
        rs1, rs2, upper = (insn >> 15) & 31, (insn >> 20) & 31, insn >> 25
        x, y = self.r[rs1], self.r[rs2]
        imm = sext(insn >> 20, 12)
        next_pc = self.pc + 4
        value = None
        if op == 0x37:  # LUI
            value = insn & 0xFFFFF000
        elif op == 0x17:  # AUIPC
            value = self.pc + (insn & 0xFFFFF000)
        elif op == 0x13:  # OP-IMM
            value = self._alu(funct, x, imm, rs2, upper, True)
        elif op == 0x33:  # OP
            expect(upper == 0 or (upper == 0x20 and funct in (0, 5)), "non-base OP")
            value = self._alu(funct, x, y, y & 31, upper, False)
        elif op == 0x03:  # LB/LH/LW/LBU/LHU
            expect(funct in (0, 1, 2, 4, 5), "unsupported load")
            width = 1 << (funct & 3)
            value = self.read((x + imm) & MASK, width)
            if funct in (0, 1):
                value = sext(value, width * 8)
        elif op == 0x23:  # SB/SH/SW
            expect(funct in (0, 1, 2), "unsupported store")
            offset = sext((upper << 5) | rd, 12)
            width = 1 << funct
            self.write((x + offset) & MASK, width, y & ((1 << (width * 8)) - 1))
        elif op == 0x63:  # BEQ/BNE/BLT/BGE/BLTU/BGEU
            offset = ((insn >> 31) << 12) | ((insn & 0x80) << 4)
            offset |= ((insn >> 20) & 0x7E0) | ((insn >> 7) & 0x1E)
            expect(funct in (0, 1, 4, 5, 6, 7), "unsupported branch")
            if funct < 2:
                take = x == y
            elif funct < 6:
                take = sext(x, 32) < sext(y, 32)
            else:
                take = x < y
            if take == (funct % 2 == 0):
                next_pc = self.pc + sext(offset, 13)
        elif op == 0x6F:  # JAL
            offset = ((insn >> 31) << 20) | (insn & 0xFF000)
            offset |= ((insn >> 9) & 0x800) | ((insn >> 20) & 0x7FE)
            value, next_pc = next_pc, self.pc + sext(offset, 21)
        elif op == 0x67 and funct == 0:  # JALR
            value, next_pc = next_pc, (x + imm) & (MASK - 1)
        elif op == 0x0F and funct == 0 and rd == rs1 == 0:  # FENCE
            pass
        elif op == 0x73 and funct in (1, 2, 3, 5, 6, 7):
            value = self._csr(funct, insn >> 20, x, rs1)
        else:
            raise ValueError(f"unsupported opcode {insn:08x} at {self.pc:#x}")
        if rd != 0 and value is not None:
            self.r[rd] = value & MASK
            if rd == 2 and STACK_START <= self.r[2] <= STACK_TOP:
                self.lowest_stack = min(self.lowest_stack, self.r[2])
        self.pc = next_pc & MASK
        self.step_count += 1

    @staticmethod
    def _alu(funct, x, y, shift, upper, immediate):
        if funct == 0:
            return x - y if not immediate and upper == 0x20 else x + y
        if funct == 1:
            expect(upper == 0, "unsupported left shift")
            return x << shift
        if funct == 2:
            return int(sext(x, 32) < (y if immediate else sext(y, 32)))
        if funct == 3:
            return int(x < (y & MASK))
        if funct == 4:
            return x ^ y
        if funct == 5:
            expect(upper in (0, 0x20), "unsupported right shift")
            return (sext(x, 32) if upper == 0x20 else x) >> shift
        if funct == 6:
            return x | y
        return x & y

    def _csr(self, funct, csr, x, rs1):
        expect(csr in self.csrs, f"unapproved CSR {csr:#x}")
        previous = self.csrs[csr]
        source = rs1 if funct & 4 else x
        kind = funct & 3
        if kind == 1:
            self.csrs[csr] = source
        elif source != 0:
            self.csrs[csr] = (previous | source) if kind == 2 else (previous & ~source)
        return previous

    def run_to_park(self, budget=3_000_000):
        expected_pc = self.image.symbols["g1diag_park"]
        while self.step_count < budget:
            previous_pc = self.pc
            self.step()
            if previous_pc == self.pc:
                offset = self.pc - APP_START
                expect(self.pc == expected_pc and self.image.code[offset:offset + 4] == PARK_WORD,
                       "unexpected self-branch")
                expect(self.csrs[0x300] & 8 == 0 and self.csrs[0x304] == 0, "interrupts enabled at park")
                expect(STACK_START <= self.r[2] <= STACK_TOP, f"invalid parked stack {self.r[2]:#x}")
                return
        raise ValueError("instruction budget exhausted before park")
