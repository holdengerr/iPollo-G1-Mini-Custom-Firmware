# Pull request map

What happened to every pull request, as of December 28, 2026. Merged means that the source was accepted. [Components](components.md) says what has been tested.

Until that day, pull requests 7 to 22 and 24 to 30 had reached only the branch `feature/continuous-g1mini-pipeline`, and the 1.2.2-beta.1 tag was not part of `main`. [Pull request 63](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/63) brought both in with their original commits.

| Pull request | Subject | Result |
|---|---|---|
| [66](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/66) | Document what exists, how far it is tested and what blocks a release | Merged |
| [65](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/65) | Refuse to mine after a G22 image mismatch and block double starts | **Open.** Needs one boot, start and restart on a miner |
| [64](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/64) | Raise fans to maximum when the temperature input is lost | **Open.** Needs a lost-sensor test on a miner |
| [63](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/63) | Integrate the custom pipeline, 1.2.2-beta.1 and the reviewed backlog | Integration of the pipeline branch, 1.2.2-beta.1 and 25 pull requests |
| [62](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/62) | Import native sessions into the tuning engine and plan repeated looks | In `main` through 63 |
| [61](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/61) | Add an offline tuning engine for recorded operating points | In `main` through 63 |
| [60](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/60) | Run native ARM mining against the installed tuned G22 | In `main` through 63 |
| [59](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/59) | Add tuned G22 held-state observer for the native ARM host | Superseded by 60 |
| [58](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/58) | Add on-device compute stop, regulator control and 10 W standby | In `main` through 63 |
| [57](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/57) | Report malformed GPIO hint samples as unknown in loader diagnostics | In `main` through 63 |
| [56](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/56) | Verify all four G22 checksums on the selected controller at startup | Consolidated into 65 |
| [55](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/55) | Detect repeated preceding responses in experimental G22 telemetry | In `main` through 63 |
| [54](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/54) | Expire fan telemetry using publication time and the supervisor deadline | In `main` through 63 |
| [53](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/53) | Check SD root and writable overlay metadata on OpenWrt | In `main` through 63 |
| [52](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/52) | Experiment with continuous diagnostic UART reception and bounded rolling publication | In `main` through 63 |
| [51](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/51) | Show stale cooling input and fan decisions on the miner dashboard | Consolidated into 64 |
| [50](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/50) | Retain onboard fan decision gaps and link PWM attempts to decisions | Consolidated into 64 |
| [49](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/49) | Encode miner statistics once while preserving the existing byte count | In `main` through 63 |
| [48](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/48) | Serialize miner start and restart before service side effects | Consolidated into 65 |
| [47](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/47) | Reconcile direct host UART writes, driver drain and result handling | In `main` through 63 |
| [46](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/46) | Keep beta.1 UART routing and frame recovery with fan protection | Consolidated into 64 |
| [45](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/45) | Request maximum fan output on loss of UART temperature and surface PWM failures | Consolidated into 64 |
| [44](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/44) | Handle 32-bit rollover during short bank initialization waits | In `main` through 63 |
| [43](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/43) | Record host issue and confirmation timing across seed refreshes | In `main` through 63 |
| [42](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/42) | Count cleanup against a single stop confirmation deadline | In `main` through 63 |
| [41](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/41) | Count watchdog restarts toward the direct host’s trial limit | In `main` through 63 |
| [40](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/40) | Separate rail readback, command values and dashboard estimates | In `main` through 63 |
| [39](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/39) | Record conservative host timing bounds for tagged temperature replies | In `main` through 63 |
| [38](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/38) | Close the mining UART when executing shell helpers | In `main` through 63 |
| [37](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/37) | Track adjacent result outcomes by frame and pending submission | In `main` through 63 |
| [36](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/36) | Add an offline host scheduler with bounded work replacement and receipt handling | In `main` through 63 |
| [35](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/35) | Account for carryover between experimental queue snapshots | In `main` through 63 |
| [34](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/34) | Add opt-in fan input diagnostics to support bundles | In `main` through 63 |
| [33](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/33) | Measure FIFO proof lifecycles with an 80-byte observer | In `main` through 63 |
| [32](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/32) | Experiment with result-specific acknowledgments across job replacement | In `main` through 63 |
| [31](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/31) | Add a bounded G22 result recorder for offline generation tests | In `main` through 63 |
| [30](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/30) | Add experimental parser v2 and paired host source | Merged into the pipeline branch, in `main` since 63 |
| [29](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/29) | Add offline ARM file-cap helper experiment | Merged into the pipeline branch, in `main` since 63 |
| [28](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/28) | Add offline four-file MCU loader snapshot experiment | Merged into the pipeline branch, in `main` since 63 |
| [27](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/27) | Add offline loader opened-byte custody experiment | Merged into the pipeline branch, in `main` since 63 |
| [26](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/26) | Add offline distinct-work proof integration fixture | Merged into the pipeline branch, in `main` since 63 |
| [25](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/25) | Integrate offline epoch supervisor into continuous pipeline | Merged into the pipeline branch, in `main` since 63 |
| [24](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/24) | Bound retained stale pool reply captures | Merged into the pipeline branch, in `main` since 63 |
| [23](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/23) | Add offline bounded epoch supervisor contract | Merged |
| [22](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/22) | Bind continuous host to long-run G22 ACK marker image | Merged into the pipeline branch, in `main` since 63 |
| [21](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/21) | Preserve full-generation ACK marker in long-run G22 runtime | Merged into the pipeline branch, in `main` since 63 |
| [20](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/20) | Document pre-CMD01 reconnect race replay | Merged into the pipeline branch, in `main` since 63 |
| [19](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/19) | Add active-work same-job reconnect continuity host | Merged into the pipeline branch, in `main` since 63 |
| [18](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/18) | Remove unused serial helper service preflight gate | Merged into the pipeline branch, in `main` since 63 |
| [17](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/17) | Add offline source C0 PAGE1 rail observation experiment | Merged into the pipeline branch, in `main` since 63 |
| [16](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/16) | Add offline source Timer0 and A4 application experiment | Merged into the pipeline branch, in `main` since 63 |
| [15](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/15) | Correct continuous-host hybrid hour status | Merged into the pipeline branch, in `main` since 63 |
| [14](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/14) | Add bounded prompt replacement for higher pool heights | Merged into the pipeline branch, in `main` since 63 |
| [13](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/13) | Add bounded successful pool reply receipt source | Merged into the pipeline branch, in `main` since 63 |
| [12](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/12) | Version fixed Grin success-reply envelope source | Merged into the pipeline branch, in `main` since 63 |
| [11](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/11) | Classify documented Grin stale replies in continuous host source | Merged into the pipeline branch, in `main` since 63 |
| [10](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/10) | Add offline journaled prompt-mining host source | Merged into the pipeline branch, in `main` since 63 |
| [9](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/9) | Correct source loader data CRC base | Merged into the pipeline branch, in `main` since 63 |
| [8](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/8) | Add offline indexed segmented submission journal | Merged into the pipeline branch, in `main` since 63 |
| [7](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/7) | Assign exact Timer0 interrupt mask in source bootstrap | Merged into the pipeline branch, in `main` since 63 |
| [6](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/6) | Add experimental batch proof verifier source | Merged |
| [5](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/5) | Publish offline generation-260 host source | Merged |
| [4](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/4) | Publish reviewed pool reply accounting source | Merged |
| [3](https://github.com/holdengerr/iPollo-G1-Mini-Custom-Firmware/pull/3) | Develop continuous custom G1 Mini pipeline | Replaced by the merged pull requests 5 to 30 |
