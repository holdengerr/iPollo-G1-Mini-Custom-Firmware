# Host parser timing at work replacement

Include span.inc before observed_delivery in the experimental direct worker. After age_note(kind) in the successful delivery branch call span_note(kind). Call (void)span_save() after age_save() following ledger closure. It uses the receiver's existing clock samples. The 480 rows occupy 11520 bytes on the tested ARM layout excluding bookkeeping. There are no new timer reads or file writes during intake.

The exclusive file frame-span.v1 starts with G1FS1, session and row count. Each subsequent line holds four decimal integers separated by single spaces, terminated by LF.

| Field | Meaning |
|---|---|
| Job | Pending job for status, confirmed job for STARTED |
| Phase | 0 for status, 1 for STARTED |
| First | Host monotonic millisecond tick supplied with the first parser byte |
| Last | Host monotonic millisecond tick supplied with the last parser byte |

Status carries no job tag and remains provisional until confirmation. A final unpaired status may occur during a failed trial. Missing or incomplete output is inconclusive. The optional file is outside the sealed ledger and cannot establish credit, safe stop or trial success.

After independently verifying a successful direct trial and launch-age.v1, call spans.reconcile(data, session, report, verified_age) with the same report and the result of age.reconcile. This reader requires the complete ordered pairs for jobs starting at one within the existing 20-job scorer limit. It checks both completion ticks and rejects first ticks before issue or prior completion.

Compare the status input span, gap from status completion to first STARTED input, and STARTED input span. A tie is below host clock resolution. Intervals include buffering and host scheduling. They do not measure wire timing, MCU work duration or physical ASIC downtime. Alignment to meter observations still requires independent clock brackets.
