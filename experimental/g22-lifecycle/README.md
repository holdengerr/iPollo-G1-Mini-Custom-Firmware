# G22 synchronous result recorder

This offline C11 experiment records milestones for a custom foreground loop that can send **one result per work generation**. The shipping image, UART protocol, pool client and operating profile are unchanged. The header has no hardware addresses or transport.

## Run the standalone test

From this directory on Linux or WSL with a C11 compiler, run

    cc -std=c11 -Wall -Wextra -Werror -O2 test_flight.c -o /tmp/test_flight
    /tmp/test_flight

Exit zero indicates success. Leave assertions enabled. The test writes 260 generations with 173 simulated completions, alternates two replacement checks and exercises skipped generations, overflow, stale writes and malformed sequences.

## Integration contract

Zero one 260-byte flight structure per session. Use an external session identifier and a single foreground owner for reading and writing. Volatile preserves observations in the build. It provides no inter-thread synchronization. Copy closed rows at a quiescent point before asynchronous transport. Concurrent access by another thread, interrupt or DMA is unsupported.

Call flight_begin once per admitted generation, starting at 1 through 65535, before staging. Each record holds the generation in the upper 16 bits. Use flight_note at existing event sites.

| Event | Evidence |
| --- | --- |
| FL_RUN | The ordinary launch write completed. Admission alone cannot establish launch. |
| FL_INITIAL_HIGH | The initial precondition failed before launch. |
| FL_POLL, FL_PREFIX, FL_RECHECK | A positive READY observation in a normal poll, a complete replacement precheck or the final replacement recheck. Low samples are omitted. |
| FL_COPIED | The result words were copied and the normal READY clear executed. |
| FL_FIFO, FL_FAILED_TX | The result send completed FIFO writes or returned failure. Partial delivery is unresolved on failure. |
| FL_DONE | A valid ACK advanced the local pending state. Its original association is unknown. |
| FL_RESCUE | One watchdog rescue. Mask with FL_RESCUES and divide by FL_RESCUE to read the count. Rescue clears never count as copies. |
| FL_FAULT, FL_GAP | A core fault or detected accounting anomaly. Exclude these from clean comparisons. Other terminal exits require separate evidence. |

The recorder cannot identify which challenge produced an overlapping result, verify wire delivery or establish pool acceptance. Some missing callbacks are undetectable. Preserve independent host validation and stale-work rejection. Multiple results or retries need per-slot accounting.

## Reading the record

Start the cursor at 1. Call flight_read_closed and persist each row or explicit missing interval before advancing to next. FL_MISSING covers the half-open interval from the cursor to next. FL_WAIT leaves the latest generation provisional. FL_INVALID requires checking session identity and cursor integrity. A poisoned session requires a fresh start.

Drain at least once per 63 new generations. Of 64 slots, one holds the active generation. In the test an endpoint-only read at generation 260 misses generations 1 through 196. The last generation stays provisional even at shutdown. Live export and target timing remain unqualified.
