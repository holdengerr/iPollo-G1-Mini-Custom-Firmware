"""Verify modeled hour-v8 work, UART and watchdog behavior at the source-owned seam."""

from pathlib import Path
import runpy
import struct

HERE = Path(__file__).resolve().parent
V7 = runpy.run_path(str(HERE / "v7_trace.py"))
V6 = V7["V6"]
GENERATION_CAP = 240
EVENT_CAP = 8192
WORK_FIXTURE_ADDRESS = 0x410002e4
RESCUE_WORD = 0x50ff0001


def linked_cap_order(work):
    require = V6["require"]
    disassembly = (work / "app.disasm.txt").read_text(encoding="ascii")
    foreground = disassembly.split("<seam_layout_entry_c>:", 1)[1].split("\n\n", 1)[0].splitlines()
    require(any("li\ta5,240" in line for line in foreground) and
            any("lui\ta5,0x40000" in line for line in foreground), "linked generation or foreground cap differs")
    calls = {}
    for name, word in (("work", "4dcffffb"), ("foreground", "4dcffffc")):
        marker, = (i for i, line in enumerate(foreground) if f"# {word} " in line)
        gate, = (line for line in foreground[marker-6:marker] if "<g1_set_clock_control_words>" in line)
        require(any("sw\t" in line and "520(" in line for line in foreground[marker+1:marker+8]),
                f"{name} cap does not publish to the expected witness slot")
        calls[name] = {"clock_call_pc": "0x" + gate.split(":", 1)[0].strip(), "witness": "0x" + word}
    return calls


def verify_v8(work, reference, command):
    rows = list(struct.iter_unpack("<III", (work / "source/async.trace").read_bytes()))
    require = V6["require"]
    slot = V6["SLOT"]
    done = (1, slot, 0x4dc400f0)
    require(rows.count(done) == 1 and (1, slot, 0x4dc100f1) not in rows, "ACK240 or ARM241 behavior differs")
    end = rows.index(done) + 1
    runs, result_reads = V6["validate_asic"](rows[:end], GENERATION_CAP)
    frames, wire_count = V6["validate_uart"](rows, GENERATION_CAP)
    input_bytes = [value >> 24 for op, address, value in rows if op == 1 and address == WORK_FIXTURE_ADDRESS]
    require(input_bytes == list(range(1, GENERATION_CAP + 1)), "modeled work inputs repeat or arrive out of order")
    suffix = V7["rescue_transactions"](RESCUE_WORD)
    require(rows[end:] == suffix, "watchdog threshold, reset access, re-strobe or witness order differs")
    decoder = runpy.run_path(str(reference / "decode_timer_marker.py"))
    decoder["test"]()
    decode = decoder["decode"]
    words = [value for op, address, value in rows if op == 1 and address == slot and 0x50 <= value >> 24 <= 0x52]
    timer_reports = [decode(word) for word in words if word != RESCUE_WORD]
    counts = [report["count"] for report in timer_reports]
    require(counts == [256, 1024, 2049, 4096, 8192] and all(
        report["kind"] == "timer_event" and report["generation"] == GENERATION_CAP
        and report["phase"] == "RUNNING" and report["progress"] == "changed" for report in timer_reports),
        "hour timer count, phase, progress, or generation differs")
    rescue = decode(RESCUE_WORD)
    require(words[-1] == RESCUE_WORD and rescue["kind"] == "watchdog_rescue" and
            rescue["generation"] == GENERATION_CAP and rescue["rescue_count"] == 1,
            "generation-240 rescue witness differs")
    V6["verify_native_limits"](work, reference, command, EVENT_CAP)
    return {"runtime_profile": "async_timer3_hour_v8", "timer_event_cap": EVENT_CAP,
            "foreground_turn_cap": 0x40000000, "watchdog_equal_sample_cap": 6, "watchdog_rescue_cap": 3,
            "modeled_asic_runs": runs, "modeled_distinct_input_frames": len(input_bytes),
            "modeled_result_reads": result_reads, "modeled_uart_frame_count": frames,
            "modeled_uart_byte_count": wire_count, "modeled_hour_timer_counts": counts,
            "modeled_rescue_transactions": len(suffix), "modeled_rescue_marker": f"0x{RESCUE_WORD:08x}",
            "native_v8_limit_controls": "pass", "linked_cap_clock_call_order": linked_cap_order(work)}
