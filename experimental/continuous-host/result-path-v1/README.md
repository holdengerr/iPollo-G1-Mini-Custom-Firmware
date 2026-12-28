# Result arrival and host queue decisions

Experimental diagnostic for the direct native worker. Include result.inc immediately before observed_delivery alongside the launch timing diagnostics. Immediately before host_rx.next, snapshot the counters with the following statement.

```c
struct result_before rb={w.h.count,w.h.repeated,w.h.deferred};
```

In the successful branch after span_note(kind), call result_note(kind,p,n,rb). After span_save() following ledger closure call (void)result_save(). The recorder uses existing host monotonic parser ticks. Storage is bounded to 480 arrivals including copies. Overflow invalidates this diagnostic without changing the queue decision. There are no clock reads or file writes added in the receive path.

The exclusive result-path.v1 file begins with G1RP1, session and count. Each line has six space-separated decimal fields terminated by LF.

| Field | Meaning |
|---|---|
| Job | Wire observation generation, independent of later verification |
| ID | Session proof identifier |
| Path | 1 enqueued, 2 identical pending copy, 3 deferred at capacity |
| Depth | Host result queue occupancy after the callback, maximum four |
| First and last | Millisecond ticks on the first and final parser bytes |

A pending copy gets no new queue slot. A deferred ID can arrive again after space becomes available. A queued ID can replay an earlier acknowledgment. None of these events establishes pool eligibility or acceptance.

After verifying the complete direct v2 trial, pass the bytes, session, in-memory integer-keyed report, validated credit bytes and matching ledger bytes to paths.reconcile in that order. Use the original validated buffers. The reader checks the trial interval, identity, FIFO transitions, aggregate counters and known lifecycle tags. It joins the matched generation by proof ID. An earlier deferred copy can share that eventual match without causing the ledger entry. A missing match remains unknown. Repeated payloads under distinct IDs remain distinct here.

This optional file is outside the sealed receipt. Missing output cannot establish zero arrivals. Rejected callbacks, physical UART timing, queueing inside the MCU and individual acknowledgment times remain outside this measurement.
