"""Decode the frozen v3-compatible and extended sustained-v6 timer witnesses."""
import json
import sys

PROGRESS = ("unsampled", "sampled_flat", "changed")
PHASE = {1: "RUNNING", 2: "ACK_PENDING"}
TERMINALS = {0x4DD4FFFC: "timer3_sticky_pending", 0x4DD4FFFD: "timer3_event_cap"}


def decode(word):
    if word in TERMINALS:
        return {"kind": "terminal", "reason": TERMINALS[word], "raw": f"0x{word:08x}"}
    if (word & 0xFF000000) == 0x4E000000:
        progress = (word >> 22) & 3
        phase = (word >> 20) & 3
        generation = (word >> 12) & 0x7F
        count = word & 0xFFF
        if word & 0x80000 or progress > 2 or phase not in PHASE or not 1 <= generation <= 64 or not 1 <= count <= 2048:
            return None
        return {"kind": "timer_event", "encoding": "extended", "raw": f"0x{word:08x}",
                "progress": PROGRESS[progress], "phase": PHASE[phase],
                "generation": generation, "count": count}
    prefix = word & 0xFFFF0000
    if prefix in (0x4DD40000, 0x4DD50000, 0x4DD60000):
        progress = (prefix >> 16) - 0x4DD4
        phase = (word >> 12) & 3
        generation = (word >> 8) & 15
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
    assert decode(0x4E080000) is None  # Reserved bit set.


if __name__ == "__main__":
    test()
    if len(sys.argv) == 1:
        print("PASS timer marker legacy/extended/terminal decoder")
    else:
        for arg in sys.argv[1:]:
            word = int(arg, 0)
            print(json.dumps(decode(word), sort_keys=True))
