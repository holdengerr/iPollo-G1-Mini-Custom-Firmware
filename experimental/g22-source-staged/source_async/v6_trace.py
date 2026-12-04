"""Validate ordered ASIC work stores and UART frames in the matched v6 traces."""

from binascii import crc_hqx
from pathlib import Path
import os
import runpy
import struct

HERE = Path(__file__).resolve().parent
REPLAY = runpy.run_path(str(HERE / "replay.py"))
RUN, READY, PROGRESS = 0x41000000, 0x41000084, 0x41000030
FIFO, SLOT = 0x4f000480, 0x4f000208
STORES = [0x41000090, 0x41000094, 0x41000028, 0x4100002c]
STORES += [0x410002e8 - 4 * i for i in range(59)] + [0x410002ec]
RESULT_READS = [0x4100008c, 0x41000088, *(0x41000100 + i * 4 for i in range(42))]


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def validate_asic(rows, generations=64):
    transfers = []
    addresses = []
    for operation, address, value in rows:
        if operation == 1 and address == RUN:
            require(value == 1 and addresses == STORES, "staging sequence or RUN value changed")
            transfers.append(addresses)
            addresses = []
        elif operation == 1 and address in STORES:
            addresses.append(address)
    result = [address for op, address, _ in rows if op == 0 and address in RESULT_READS]
    clears = [value for op, address, value in rows if op == 1 and address == READY]
    require(len(transfers) == generations and not addresses and result == RESULT_READS and clears == [0],
            "wrong number of work generations, result reads or READY clears")
    require(sum(op == 0 and address == PROGRESS for op, address, _ in rows) == generations + 2,
            "changed work-baseline or sparse progress read count")
    return len(transfers), len(result)


def validate_uart(rows, generations=64):
    wire = bytes(value for op, address, value in rows if op == 1 and address == FIFO)
    at = 0
    commands = [3, 1] * generations + [4]
    for command in commands:
        span = 186 if command == 4 else 8
        frame = wire[at:at + span]
        require(len(frame) == span and frame[:4] == bytes((0xff, 0x55, command, 0)), "unexpected UART frame")
        require(crc_hqx(frame[2:-2], 0) == int.from_bytes(frame[-2:], "big"), "UART frame CRC mismatch")
        at += span
    require(at == len(wire), "unexpected trailing UART data")
    return len(commands), len(wire)


def verify_native_limits(work, reference, command, cap=2048):
    linux = REPLAY["linux"]
    prefix = ["wsl", "-e"] if os.name == "nt" else []
    core = HERE / "reference/async_core.c"
    receipts = []
    for name in ("hybrid", "source"):
        runtime = work / name
        fixture = runtime / "test_backend.c"
        fixture.write_bytes((reference / "test_backend.c").read_bytes())
        executable = linux(runtime / "native_timer_control")
        command([*prefix, "cc", "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                 "-DTIMER3_MIN_EVENT_GAP=4096", "-DPROGRESS_SAMPLE_INTERVAL=16", "-I", linux(core.parent),
                 linux(fixture), linux(core), "-o", executable], runtime)
        receipts.append(command([*prefix, executable], runtime))
    require(len(set(receipts)) == 1 and f"{cap}-event cap" in receipts[0], "native limit replay failed")


def verify_v6(work, reference, command):
    rows = list(struct.iter_unpack("<III", (work / "source/async.trace").read_bytes()))
    runs, result_reads = validate_asic(rows)
    frames, wire_count = validate_uart(rows)
    words = [value for op, address, value in rows if op == 1 and address == SLOT]
    require(words[-1] == 0x4dc40040 and 0x4dc10041 not in words, "ACK64 or ARM65 behavior differs")
    decode = runpy.run_path(str(reference / "decode_timer_marker.py"))
    decode["test"]()
    counts = {decode["decode"](word)["count"] for word in words if word >> 24 == 0x4e}
    require(counts == {256, 1024}, "extended v6 timer marker decode differs")
    verify_native_limits(work, reference, command)
    return {"runtime_profile": "async_timer3_sustained_v6", "timer_event_cap": 2048,
            "foreground_turn_cap": 0x4000000, "modeled_asic_runs": runs, "modeled_result_reads": result_reads,
            "modeled_uart_frame_count": frames, "modeled_uart_byte_count": wire_count,
            "modeled_v6_timer_decoder_counts": sorted(counts), "native_v6_limit_controls": "pass"}
