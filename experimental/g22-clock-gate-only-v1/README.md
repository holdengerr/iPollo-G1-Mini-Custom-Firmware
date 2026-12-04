# G22 hour-v8 clock-gate callback only

This source-only profile isolates one callback in the frozen hour-v8 hybrid. It replaces the retained gate helper at MCU address `0x16070` in the instruction replay. The source writes the 32-bit value `0x10001` to `0x40000100` and then `0x40000118`. The original instruction path performs the same two writes.

The model retargets a single non-linking tail jump at `0x17ed4` from `0x00078067` to `0x1690106f`. The new leaf occupies `[0x1983c, 0x19854)`, with no stack or data loads. Both original sensor transfer instructions, their paths at `0x164c4` and `0x16674`, and all other original application bytes are preserved in the model. [Source leaf](clock_gate.c)

## Reproduce offline

Use Python, Capstone 5.0.7 and the same Espressif RV32 toolchain as the parent bootstrap. Set `G1_RISCV_TOOL_BIN` if needed. The application must be an external authorized copy of the frozen hour-v8 flat image, SHA-256 `1941ad3ff204b35d065d8fb2c1aba6135dd9185d5b675d60d8158a2c0327b972`. Its source files and the clock-gate profile contain no firmware image. [Bootstrap build](../g22-bootstrap/README.md) · [Parent callback replay](../g22-hybrid-callbacks-v1/README.md)

```powershell
python -B experimental/g22-clock-gate-only-v1/replay.py --baseline PATH_TO_HOUR_V8_APP
```

The test links the leaf twice in scratch storage, checks the identical six instructions, and composes the replay image in memory. It exercises the direct tail return, sensor0 RUN admission and veto, sensor1 normal, hot, invalid and threshold behavior, and interruptions at each gate write. A reversed-store control establishes that the replay detects a change in order. The normal lifecycle matches 344 ordered MMIO events and 202 UART bytes through the exact CMD05 ACK. Neither gate implementation is called in that ordinary work-to-ACK control. [Replay](replay.py)

The model verifies instructions, ordered I/O and caller behavior. The two gate-control stores do not independently establish an electrical clock-stop effect. A normal physical mining proof would leave execution of the replacement gate path unconfirmed. The stock loader, early rails, clocks, ADC, Timer0 and A4 parser remain dependencies. This profile retains no app, loader, sidecar or deployment output. It does not modify the hour-v8 or V9 candidates and has no physical qualification.
