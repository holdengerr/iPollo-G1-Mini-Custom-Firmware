"""Compare exact hour-v8 work-to-CMD05 instructions with mock peripheral data."""

from binascii import crc_hqx
from hashlib import sha256
import json
from pathlib import Path
import runpy
import struct

HERE = Path(__file__).resolve().parent
MODEL = runpy.run_path(str(HERE / "replay.py"))
SESSION, WORK, UART = (MODEL[name] for name in ("SESSION", "WORK", "UART"))
READY = 0x41000084
REPORT = 0x4f000208
RESULT_ADDRESSES = (0x4100008c, 0x41000088, *(0x41000100 + 4 * index for index in range(42)))


def require(condition, detail):
    if not condition:
        raise ValueError(detail)


def lifecycle(image):
    m = MODEL["Replay"](image, (820, 863), baseline=17, trims=(2, 3, 5, 4))
    ops = 0x4800
    # The exact shared runtime callbacks. async_init copies this task-local
    # fixture table into the real frozen runtime state.
    m.ram[ops:ops + 32] = struct.pack("<8I", SESSION, 0x183e8, 0x17fd8, 0x181a8, 0x18044,
                                      0x18134, 0x18334, 0x18144)
    frame = bytearray((index * 7 + 3) & 0xff for index in range(260))
    frame[:4] = bytes.fromhex("ff550000")
    frame[-2:] = crc_hqx(frame[2:-2], 0).to_bytes(2, "big")
    m.ram[WORK:WORK + len(frame)] = frame
    m.r[10:12] = [SESSION, ops]
    m.execute(0x18b54)
    m.r[10:13] = [SESSION, 1, WORK]
    m.execute(0x18bbc)
    require(m.r[10] == 1 and m.ram[SESSION] == 1, "work was not staged and accepted")
    m.r[10] = SESSION
    m.execute(0x18e00)
    require(m.r[10] == 1 and m.ram[SESSION] == 1, "READY-low poll differs")
    m.ports[READY] = 1
    for i, address in enumerate(RESULT_ADDRESSES):
        m.ports[address] = 0x10203040 + i * 0x101
    m.r[10] = SESSION
    m.execute(0x18e00)
    require(m.r[10] == 1 and m.ram[SESSION] == 2, "mock result not placed in ACK_PENDING")
    ack_at = WORK + 0x200
    m.ram[ack_at:ack_at + 8] = bytes.fromhex("ff550500a5a5bb80")
    m.r[10:12] = [SESSION, ack_at]
    m.execute(0x18ec8)
    require(m.r[10] == 0 and m.ram[SESSION] == 2, "wrong ACK was accepted")
    m.ram[ack_at:ack_at + 8] = bytes.fromhex("ff550500a5a5bb81")
    m.r[10:12] = [SESSION, ack_at]
    m.execute(0x18ec8)
    require(m.r[10] == 1 and m.ram[SESSION] == 0, "exact ACK did not return to idle")
    reads = [address for direction, address, _, _ in m.trace if direction == 0 and address in RESULT_ADDRESSES]
    require(tuple(reads) == RESULT_ADDRESSES, "result words did not match 44-word snapshot order")
    tx = bytes(value & 0xff for direction, address, _, value in m.trace if direction and address == UART)
    sizes = (8, 8, 186)  # Status, positive CMD01, CMD04
    require(len(tx) == sum(sizes), f"unexpected UART count: {len(tx)}")
    cursor = 0
    for width, command in zip(sizes, (3, 1, 4)):
        current = tx[cursor:cursor + width]
        cursor += width
        require(current[:4] == bytes((0xff, 0x55, command, 0)) and
                crc_hqx(current[2:-2], 0) == int.from_bytes(current[-2:], "big"),
                "synthetic frame type or CRC differs")
    marks = [value for direction, address, _, value in m.trace if direction and address == REPORT]
    require(marks[-2:] == [0x4dc40001, 0x4dc10002], "exact ACK did not publish DONE then next ARM")
    return m, tx, marks


def compare(base, patch):
    left, right = (lifecycle(blob) for blob in (base, patch))
    require(left[0].trace == right[0].trace and left[1:] == right[1:], "exact phase replay differs")
    require(left[0].ram[SESSION:SESSION + 0x364] == right[0].ram[SESSION:SESSION + 0x364],
            "exact phase replay state differs")
    report = {"matched_mmio_events": len(right[0].trace), "uart_bytes": len(right[1]),
              "ready_result_reads": 44, "wrong_ack_rejected": True, "exact_ack_accepted": True,
              "uart_sha256": sha256(right[1]).hexdigest(),
              "markers": [hex(value) for value in right[2]], "candidate_lowest_accessed_stack": hex(right[0].low),
              "trace_sha256": sha256(json.dumps(right[0].trace, separators=(",", ":")).encode()).hexdigest(),
              "mock_result_payload": True}
    return report
