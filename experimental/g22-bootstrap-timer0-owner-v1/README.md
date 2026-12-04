# G22 bootstrap Timer0 ownership v1

This source profile changes one operation in the existing pre-work bootstrap. It sets `mie` to exactly `0x80` before enabling global interrupts. The existing bootstrap ORs in `0x80`, which can preserve interrupt sources owned by an earlier environment. The existing trap handler services Timer0 and enters its trap-failure path for an interrupt without Timer0 pending.

```diff
-    __asm__ volatile("csrs mie, %0\n csrsi mstatus, 8" : : "r"(mie_timer) : "memory");
+    __asm__ volatile("csrw mie, %0\n csrsi mstatus, 8" : : "r"(mie_timer) : "memory");
```

The linked held bootstrap differs at loaded PC `0x10348` only. `0x3047a073` becomes `0x30479073`, with `a5=0x80` in both. Original and changed link layouts and symbols match. The independently rebuilt changed application code has SHA-256 `70e6937bf2a7d4ec5aff626e23d0dc9333de2d50d2b71cec1d5bf80e352386e2`. [Source transform](timer0_source.py)

## Offline replay

Run `python -B experimental/g22-bootstrap-timer0-owner-v1/replay.py` from the checkout. It uses the existing bootstrap build and tracked instruction interpreter, with the RV32 compiler located by the existing `G1_RISCV_TOOL_BIN` option. It builds the original once and the changed profile twice in temporary storage, verifies the exact image digests and single instruction difference, and releases all temporary build artifacts. The transform rejects a changed baseline source. [Replay](replay.py) · [Base bootstrap](../g22-bootstrap/README.md)

| Modeled entry condition | Original or profile | Result |
| --- | --- | --- |
| Prior `mie=0x800`, foreign interrupt injected if enabled | Original | `mie=0x880`, trap-fail witness `0x4643ff01` |
| Same prior state and injection rule | Timer0 ownership | `mie=0x80`, Timer0 acknowledge, tick increment and return |
| Clean prior `mie=0` | Timer0 ownership | Same Timer0 path returns |
| Synchronous exception injected after enabling interrupts | Timer0 ownership | Original trap-fail witness |

The test uses the complete linked held bootstrap through the first global interrupt enable. It verifies ordered UART and Timer0 setup writes, stack bounds, the exact Timer0 acknowledge and tick update, and restored integer registers and return PC. It stops before modeling any regulator, clock, ADC or ASIC transactions.

The injected interrupt conditions establish model behavior. They supply no physical evidence about the stock loader’s inherited `mie`, G22 interrupt arrival timing, startup rails, A4 delivery or first executable selection. The stock-free staged loader remains unqualified. The profile adds source and tests without producing a deployable package or changing the existing bootstrap and hour-v9 profiles.
