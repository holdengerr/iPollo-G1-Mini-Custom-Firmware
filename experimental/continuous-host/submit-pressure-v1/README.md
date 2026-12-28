# Defer a submit when the Linux socket accepted no bytes

Experimental native host change. Call `apply(root)` once on a disposable credit-enabled direct host tree with `src/reactor.c`, `src/pool.h` and `src/pool.c`. Rebuild the reactor. This fragment depends on the existing synchronous submit callback, the pending ID guard and the GP_DEFER path. It is not a complete firmware distribution.

A writable poll can be followed by a nonblocking stream send returning -1 with EAGAIN or EWOULDBLOCK. The old reactor recorded a short write and disconnected. In this specific case the new path skips credit logging, releases the pending slot, retires the request ID and leaves the original ledger row and write deadline in place. On a later writable turn the host must check current job, connection, validity and time again. It serializes afresh. No queued line survives.

Zero returns, partial sends and other errors remain terminal. No change to UART traffic, protection settings, pool login or template requests.

An offline Linux socket-pair test injected backpressure at the submit syscall with an archived proof. Retained work sent once under the next ID. A clean replacement suppressed the proof. Two consecutive deferrals expired at the original deadline. A 13-byte partial send, zero return and EPIPE remained terminal. The baseline disconnected on the first injected backpressure event.

Physical frequency and performance impact are unknown. An ID gap also occurs on a pre-send input race. Do not count gaps as socket refusals.
