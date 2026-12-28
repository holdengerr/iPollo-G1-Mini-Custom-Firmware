# Temperature admission for the bounded G22 sender

Only for the direct sender with thermal_span, TEMP_MAX_DELAY 1024 and one spare turn. Apply span_rule.apply to a disposable receiver.c source string. Wrap the matching thermal join function with span_rule.guard before receipt analysis. Existing sample order, tag, phase, CRC and timing checks still apply. Older senders using the full remaining lease have a different contract.

A 24-byte frame requires at least 25 remaining turns when transmission starts. A 28-byte tagged frame requires 29. The receiver can therefore reject ages above 999 or 995 respectively. The queue can reduce this allowance further. Host timestamps cannot establish the outstanding MCU retry budget. No change to the MCU, clock or thermal stop.

For a disposable host tree with src/receiver.c and protocol/wire.c run python3 -B check.py path/to/host. This checks CRC-valid frames immediately on either side of the two limits with a native C compiler. The C fixture starts after A4 and tests the temperature parser only.

### Paired integration result

The isolated 12-second refresh ARM build reproduced the original receiver object before applying this change. The rebuilt sender-specific receiver passed both frame-length boundaries under Cortex-A7 emulation. The worker link map selected the revised archive member and the parent library contained identical receiver bytes. The launch journal retained observed launches and an unknown launch after a trace gap. The proof-origin and cancellation tests used saved V8 proof inputs. This was a temporary private build. There was no live G22 timing test, pool trial or measured performance change.

## Matched 12 and 16 second worker builds

The generated ARM worker C sources differ only in sc_init's refresh interval and the corresponding dispatch_print record. Both keep 30 s assignment validity. The parent pins the chosen worker digest, so do not mix libraries. Both isolated builds used the same bounded temperature receiver, proof-origin checks and launch export. The 16 s build passed the paired link and ARM checks. No hardware run or gain established.

Keep 12 s first. For a comparable quiet 12 s refresh with a measured interstatus gap of 16,000 ms or more, adding 4,000 ms would reach the strict 20,000 ms limit under unchanged other delays. Do not extrapolate from startup or changed work. Separately 131,072 turns/s over 16 s without a matching ACK reaches 2,097,152 turns, the MCU lease limit. These are screening assumptions only. Faster service or higher latency can exhaust either margin. The synthetic 15,975 ms status gap does not qualify either clock. Require physical status and turn observations before comparison.
