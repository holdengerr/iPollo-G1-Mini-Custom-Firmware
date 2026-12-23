# Direct host serial accounting

Run `python -B check.py` here. The example contains synthetic numeric counts only. This is the serial subset of the experimental host scorer. It neither contacts hardware nor validates a deployment, proof, entire receipt or pool credit.

Pass the ordered lifecycle lines without newline terminators to `serial_accounting(lines)` after independently checking receipt integrity. The function expects the G1L1 header, host_rx, host_tx and service rows in that order. Removing the two host rows puts the temps row at zero-based index 9 plus the query count. Other rows remain the responsibility of the full lifecycle scorer. The check script shows the minimum layout using placeholders for those rows.

The receive row counts startup and reactor bytes, parser calls, false returns, rejected callbacks, delivered bytes, remaining bytes and a failure flag. The remaining eight values count startup replies, status, start, repeated start, results, trace pages, ordinary temperatures and tagged temperatures. Require exact byte conservation and no parser residue for a clean finish.

The transmit row covers the reactor only. In order it records job writes, ACK writes, query writes, drained queries, full writes, driver empty receipts, pending drain deadline, last write and last empty in monotonic milliseconds, serial pressure, pending repeats, queue deferrals and final queue depth. Serial pressure excludes the separate query pressure counter. A repeat here matches an identical result still pending. A deferral occurs when the queue is full and the host withholds its ACK.

For a clean finish, every delivered result must be accounted for by an ACK write, a pending repeat or a queue deferral. The driver must report empty for every complete write. Neither condition proves that the MCU received the ACK or retired the result. Compare against generation-linked MCU observations before attributing loss.

## Direct result timing

After checking session integrity, issue count and job bindings, pass result tuples to `turns.timing(rows)`. Each tuple holds result ID, capture generation, extraction turn, extracted flag, enqueued flag, first complete FIFO send turn, attempts, received frames, ACK writes, host verdict, terminal turn, terminal type, retired verdict and replacing generation. Check any nonzero replacement against the issued generations before calling. Use only the first 14 fields if a separate rescue epoch follows. Keep the original journal and censor flags.

A terminal type of 8 means cleared before a complete send, 9 means cleared after a send and 10 means retired. A zero terminal is unresolved. A missing replacing generation can mean the journal ended between a clear and the launch. A host frame without a corresponding extraction event remains unattributed to an extraction time. The summaries use MCU foreground turns, with no conversion to elapsed seconds. First send ends at the final FIFO write. A retry can occur before retirement. Missing observations can bias the completed intervals.

Run `python -B check_turns.py` for synthetic examples.
