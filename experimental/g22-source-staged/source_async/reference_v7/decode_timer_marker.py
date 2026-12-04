"""Decode sustained-v7 timer, rescue, and terminal witnesses."""
import json
import sys

PROGRESS = ("unsampled", "sampled_flat", "changed", "rescued")
PHASE = {1: "RUNNING", 2: "ACK_PENDING"}
TERMINALS = {0x4DD4FFFC: "timer3_sticky_pending", 0x4DD4FFFD: "timer3_event_cap",
             0x4DD7FFFD: "watchdog_rescue_cap"}


def decode(word):
    if word in TERMINALS:
        return {"kind": "terminal", "reason": TERMINALS[word], "raw": f"0x{word:08x}"}
    if (word & 0xFF000000) == 0x4E000000:
        progress = (word >> 22) & 3
        phase = (word >> 20) & 3
        generation = (word >> 12) & 0x7F
        count = word & 0xFFF
        if word & 0x80000 or not 1 <= generation <= 64:
            return None
        if progress == 3 and phase == 3 and 1 <= count <= 3:
            return {"kind": "watchdog_rescue", "encoding": "extended", "raw": f"0x{word:08x}",
                    "generation": generation, "rescue_count": count}
        if phase not in PHASE or not 1 <= count <= 2048:
            return None
        return {"kind": "timer_event", "encoding": "extended", "raw": f"0x{word:08x}",
                "progress": PROGRESS[progress], "phase": PHASE[phase],
                "generation": generation, "count": count}
    prefix = word & 0xFFFF0000
    if prefix in (0x4DD40000, 0x4DD50000, 0x4DD60000, 0x4DD70000):
        progress = (prefix >> 16) - 0x4DD4
        phase = (word >> 12) & 3
        generation = (word >> 8) & 15
        if progress == 3 and phase == 0 and 1 <= generation <= 15 and 1 <= (word & 0xff) <= 3:
            return {"kind": "watchdog_rescue", "encoding": "legacy", "raw": f"0x{word:08x}",
                    "generation": generation, "rescue_count": word & 0xff}
        count = (((word >> 6) & 0x300) | (word & 0xFF))
        if phase not in PHASE or not 1 <= generation <= 15 or not 1 <= count <= 1023:
            return None
        return {"kind": "timer_event", "encoding": "legacy", "raw": f"0x{word:08x}",
                "progress": PROGRESS[progress], "phase": PHASE[phase],
                "generation": generation, "count": count}
    return None


def test():
    old = decode(0x4DD558FF)
    assert old == {"kind": "timer_event", "encoding": "legacy", "raw": "0x4dd558ff",
                   "progress": "sampled_flat", "phase": "RUNNING", "generation": 8, "count": 511}
    extended = 0x4E000000 | 2 << 22 | 1 << 20 | 64 << 12 | 2048
    assert decode(extended)["count"] == 2048 and decode(extended)["generation"] == 64
    assert decode(0x4DD4FFFD)["reason"] == "timer3_event_cap"
    assert decode(0x4DD7FFFD)["reason"] == "watchdog_rescue_cap"
    assert decode(0x4DD70101)["rescue_count"] == 1
    assert decode(0x4E000000 | 3 << 22 | 3 << 20 | 64 << 12 | 3)["generation"] == 64
    assert decode(0x4E080000) is None  # Reserved bit set.


if __name__ == "__main__":
    test()
    if len(sys.argv) == 1:
        print("PASS timer marker legacy/extended/terminal decoder")
    else:
        for arg in sys.argv[1:]:
            word = int(arg, 0)
            print(json.dumps(decode(word), sort_keys=True))
