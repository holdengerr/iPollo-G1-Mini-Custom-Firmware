# G22 temperature conversion guard

Offline mailbox candidate only. Apply guarded(data) from domain.py to an isolated copy of calibration.c matching the embedded SHA-256. The original source and toolchain are separate dependencies. This transform does not install firmware.

Eight 10-bit startup readings minus 4096 produce a signed baseline from -4096 through 4088. Adding 4096 modulo 2^32 recovers the original sum. Four current readings total 0 through 4092. The pinned scale times delta minus 173 first becomes nonnegative at 1772. Smaller differences can wrap before scaling or clamp to zero and then receive a positive trim. Reject them even if trimming would yield plausible decimal digits. This is conservative near the lower edge and requires physical characterization.

In a native harness using the pinned software floating point implementation, 2048 of 4088 negative differences passed the original direct sensor validity check at zero trim. The guard admitted zero. At delta 1771 with positive trim one the old result was 0x0010 and the new result was 0xffff. Delta 1772 still returns 0x0010 with that trim. A baseline of -100 with sum 3200 still gives 0x1492.

The guard preserves ADC closure and trim reads. Both channels reject 0xffff. Sensor 1 passed comparison against host double arithmetic for all 8189 nonnegative differences with six trim pairs. The mailbox application grew from 27744 to 27812 bytes with a 768-byte gap before the boot stack. No physical incidence, temperature accuracy, stuck sensor detection, protection timing or throughput improvement established.
