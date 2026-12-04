"""Grade the exact watchdog rescue / UART differential at the source-owned v7 seam."""

from hashlib import sha256
from pathlib import Path
import runpy
import struct

HERE = Path(__file__).resolve().parent
V6 = runpy.run_path(str(HERE / "v6_trace.py"))
V6_ASYNC_TRACE = "374581ce0ea6fa8d5a05bec6d056400f0de74edd3fa65b66fcf29ab04309fbfd"
RESCUE_WORD = 0x4ef40001
READY, PROGRESS, RUN, SLOT = V6["READY"], V6["PROGRESS"], V6["RUN"], V6["SLOT"]
META_2C = 0x4100002c
RESET = [
    (1, 0x40000100, 0x10000), (1, 0x40000118, 0x10000),
    (0, 0x400000a0, 0x40), (1, 0x400000a0, 0), (1, 0x400000a4, 0),
    (0, 0x400000a0, 0), (1, 0x400000a0, 0x40),
    (1, 0x400000a4, 0xffff), (1, 0x400000a4, 0xffffffff),
]


def rescue_transactions(word):
    flat = [(0, READY, 0), (0, PROGRESS, 0x12345679)] * 6
    return flat + RESET + [(1, READY, 0)] * 20 + [
        (0, META_2C, 0x12340000), (1, META_2C, 0x12350000), (1, RUN, 1), (1, SLOT, word),
    ]


def verify_v7(work, reference, command):
    require = V6["require"]
    trace = (work / "source/async.trace").read_bytes()
    rows = list(struct.iter_unpack("<III", trace))
    end = rows.index((1, SLOT, 0x4dc40040)) + 1
    require(sha256(trace[:12 * end]).hexdigest() == V6_ASYNC_TRACE,
            "v7 ordinary work, result, ACK, or timer trace differs from frozen v6")
    runs, result_reads = V6["validate_asic"](rows[:end])
    frames, wire_count = V6["validate_uart"](rows)
    suffix = rescue_transactions(RESCUE_WORD)
    require(rows[end:] == suffix, "watchdog threshold, reset access, re-strobe or witness order differs")
    decode = runpy.run_path(str(reference / "decode_timer_marker.py"))
    decode["test"]()
    rescue = decode["decode"](RESCUE_WORD)
    require(rescue["kind"] == "watchdog_rescue" and rescue["generation"] == 64 and rescue["rescue_count"] == 1,
            "extended watchdog marker decode differs")
    V6["verify_native_limits"](work, reference, command)
    return {"runtime_profile": "async_timer3_sustained_watchdog_v7", "timer_event_cap": 2048,
            "foreground_turn_cap": 0x4000000, "watchdog_equal_sample_cap": 6, "watchdog_rescue_cap": 3,
            "modeled_asic_runs": runs, "modeled_result_reads": result_reads, "modeled_uart_frame_count": frames,
            "modeled_uart_byte_count": wire_count, "identical_pre_rescue_v6_transactions": end,
            "modeled_rescue_transactions": len(suffix), "modeled_reset_helper_transactions": len(RESET),
            "modeled_rescue_marker": f"0x{RESCUE_WORD:08x}", "native_v7_limit_controls": "pass"}
