# Saving a result before watchdog recovery

The ordinary low READY poll can select the sixth unchanged progress sample. Recovery then resets the gates and clears READY twenty times. A result becoming visible during that interval can disappear without an extraction. This is a software ordering risk. Its frequency and effect on silicon are unknown.

Apply capture_before_reset to the isolated guarded control MCU sources with the shared pressure journal. It makes one extra READY read when a queue slot exists just before protected reset. A high level uses the ordinary collection, CRC and queue path. Both the check and copy lie inside the existing recovery window. A capture error stops with STOP_CAPTURE. Protected reset rechecks freshness. No threshold, rescue count or reset sequence changes.

In the hosted boundary test a scripted latch rises during the progress read. The control transmits zero results and the candidate transmits one. Without the rise both transmit zero. All four cases execute one rescue. The local trace confirms extraction and enqueue at epoch zero followed by a rescue at epoch one. No physical timing, host lifecycle join, proof validity or pool credit follows from this test.

The second read cannot close the remaining interval to reset. Full queues skip it. A fresh copy adds 44 data reads and must fit the original protection window. Count capture calls separately from physical register reads. A watchdog-advancing low sample and extraction can now share a turn. Do not exclude that turn from the low-sample budget.

Guarded RV32I control 28112 bytes, candidate 28204 bytes. Only async_runtime.c differs across the staged MCU sources. The clock remains unavailable. Keep this candidate offline. A physical comparison needs a protected clock and a confirmed pre-rescue extraction followed through independent verification and credit.
