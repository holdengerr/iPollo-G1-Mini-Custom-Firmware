# Separate wire observation from verified work in the proof ledger

Experimental G1PL0002 only. Apply overlay.py once to a disposable direct host source tree. The caller must independently establish both identities and eligibility before using pl_commit_origin. Ordinary pl_commit and preview still use the wire generation for both. No new submission path is enabled.

New files retain the 512-byte row. Bytes 28 through 31 hold the matched job. Byte 507 holds the observed generation under the existing row checksum. The supported range is 1 through AD_JOBS (240), with origin no later than observation. The format rejects v1 files. Never convert frozen ledgers in place.

The pool-facing job stays with the verified work. Exact ID replay, pending and parked rows and archived ACK lookup bind the wire generation. The duplicate proof key ignores observation changes. Reopened historical rows cannot grant live ACK authority.

An isolated ARM test used two archived proofs from the V8 generation 63 work, observed during 63 and 64. It exercised asynchronous commits, duplicate handling, displaced receipt lookup, changed tag rejection, revoked retry and historical reopen. Existing staged successor tests agreed on native Linux and ARM for equal tags. Distinct-tag preview and parked successor integration remain untested.

Before integration update the parent file validator, credit reconstruction and lifecycle join, and use the same verified identity in preview and final admission. This fragment is incompatible with the existing v1-only scoring path. No physical deployment or throughput measurement.

## Parent receipt reader

Apply parent.py to the pinned parent record.c text in a separate v2 build. The original v1 reader expects service immediately after G1L1. A native fixture reproduced rejection of the current worker telemetry prefix with an empty v1 ledger. The v2 reader requires host_rx, host_tx and snapshot before service and handshake. It checks every row's sequence, session, generation bounds, confirmed start and checksum chain, including for the 128-row limit. A separate scorer must still check actual started generations, matching work, proof, request and reply. No complete v2 trial has been qualified.

## ARM integration of the v2 ledger

The first combined build used an old controller header. The staged include path now takes precedence. ARM static assertions on both headers and independent review confirmed a 512-byte in-memory record, proof at offset 324 and the new observation field in former padding at 510. The disk observation byte remains 507.

Checking the linked binaries exposed a second v1 ledger in the parent archive even after replacing its record validator. Compare the original admission, proof ledger and reactor objects in both archives before substitution. Require byte-identical updated objects across the two archives before linking. Both linked checks now contain v2 and no v1 marker. ARM controller replay also verified the actual output ledger header. The revised parent archive passed exact direct prefix, empty and full ledger and negative format cases under QEMU.

The 12 s and 16 s temporary builds both exited 0. Each worker was 3,599,944 bytes and each parent library 174,140 bytes. The linked parent executable was a refusal test harness. It did not run a successful trial. The archived proof test and parent format tests used separate inputs. No single worker receipt was independently scored end to end. No hardware contact, installation, protection qualification or performance result.

## ARM export and parent receipt

The isolated ARM controller used the two archived generation 63 nonce and proof payloads under a later observation tag. The test used the synthetic direct status trailer, synthetic assignment timing, a local send callback and two scripted positive replies. Both pending requests were settled before disconnect. The actual credit exporter emitted the proof ledger's two matched-origin rows. Independent scoring before and after the ARM parent recorded the file hashes returned two difficulty-one credits and **one distinct accepted header**. Both stored observation tags were 2 and the original assignment was 1.

The parent test used synthetic lifecycle and drain metadata. It sealed the same proof and credit bytes without rewriting either file. This tests the parent envelope and the credit scorer only. The full scorer stopped at the absent independent timing.v1 before checking the lifecycle. No hardware or live pool was contacted. No multi-job qualification or physical rate follows.
