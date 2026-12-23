## Submission timing by original assignment

Call ages(credit, ledger, jobs) in age.py only after validating the same credit bytes, G1PL0002 ledger and schedule. The helper does not verify files independently. It returns local numeric timing rows, with observation and origin kept separate. It emits no proof, nonce, pool job ID or raw pool message.

The original assignment registration is issue_ms minus assignment_age_at_issue_ms, including across same-assignment seed refreshes. Its expiry is registration plus 30000 ms. Check the original 32-bit deadline, lift the binding stamp relative to the later guard and require the observed STARTED observation by binding. A guard exactly at expiry fails. A response recorded after expiry can be legitimate. Negative remaining time at reply is retained.

Send check means the last sampled pre-write host guard. Reply means host processing of the reply. These timestamps cannot establish syscall completion, network latency or the instant of ASIC extraction. Differences of floored host timestamps have up to one millisecond rounding uncertainty.

An offline ARM export fixture used synthetic registration times and scripted replies with two archived proof payloads. Both were bound to local origin 1 and observed under 2. The final check was 10 ms after original registration, leaving 29990 ms. Separate boundary tests covered a 32-bit wrap, a reply after expiry and a guard exactly at expiry. The fixture lacks independent timing coverage and does not qualify a physical trial.
