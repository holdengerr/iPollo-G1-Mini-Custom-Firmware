# Prior-CMD04 observational host profile

Source only. This is a separately versioned evidence correction to the frozen hour-v8 host; it is not an automatic mining-recovery policy or operator package.

When a full CRC-valid old CMD04 arrives during a newer CMD01 wait, the candidate records the frame, tests the immediate prior work mathematically and against its sensor bytes, checks duplicate identity, and records both matched and awaiting generations. Only a unique exact prior proof with an independently read matching RESULT or phase-2 ACK_PENDING witness receives one exact CMD05. The event labels the acknowledged generation, then the host stops without submitting that proof or re-dispatching work. An incomplete frame, wrong witness, duplicate or unmatched proof gets no ACK. The phase-2 decoder accepts progress classes 0–3, including non-rescued flat or changed states; progress bits alone do not determine ACK eligibility.

The source is deterministically reconstructed by `build_candidate.py` from an **externally supplied** frozen hour-v8 host with SHA-256 in `PINS.json`. The two insertion fragments are included; no vendor binary, pool payload, credential or live archive is included.

Offline reproduction:

```powershell
python -B build_candidate.py --base <external-frozen-hour-host.lua>
```

The focused fake-pool test requires WSL QEMU, the project's external frozen replay harness and its saved UART capture. Run `test_focused_replay.py` under WSL with `G1_FROZEN_REPLAY`, `G1_CANDIDATE_HOST` and `G1_SAVED_UART` pointing to those three external inputs. It tests five attributed RESULT/phase-2 marker variants, the saved malformed suffix with no blind ACK, and wrong-witness rejection. These are modeled tests; they do not qualify physical wire delivery. A continuation policy must be separately versioned and tested.
