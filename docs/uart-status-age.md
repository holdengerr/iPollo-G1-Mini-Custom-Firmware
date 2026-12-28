# UART status age in the development reader

The existing UART counter tracks bytes returned by runtime reads after the startup drain. A ring stores the byte ranges and read completion times of the latest 64 nonempty chunks. It contains no frame payloads. Removing leading noise or consuming another frame leaves absolute positions unchanged.

For a complete status frame the reader associates the first and last bytes with their chunks. The first read completion provides the freshness reference. A more recent live sensor can remain valid independently. A temperature read from the serial buffer must not gain extra lifetime while waiting for parsing or statistics output. The reader cannot tell how long data waited inside a device or driver before the read returned.

| Field | Interpretation |
|---|---|
| uart_runtime_rx_bytes, uart_rx_chunks | Runtime read volume and nonempty chunks |
| uart_rx_last_s | Latest nonempty read return |
| uart_status_end_byte | One-based position of the final decoded status byte |
| uart_status_first_read_s, uart_status_last_read_s | Read returns for the first and last byte of that status |
| uart_status_decode_s | Time at the status decoder |
| uart_status_max_buffer_s | Largest observed time from first read return to decoding for a tracked status |
| uart_status_untracked, uart_status_expired | Missing or inconsistent timing, and expired tracked frames respectively |
| stats_encode_start_s | Start of the current statistics encoding |
| previous_encode_start_s, previous_publish_done_s | Prior successful publication, including encoding, writing, close and rename |
| stats_publish_errors | Detected failures opening, writing, closing or renaming the statistics file |

The fields ending in _s use device uptime. Negative one means unavailable. Some values appear only after their first event. Use the same process and boot for elapsed differences. The publication times refer to different snapshots and should be compared in pairs.

For UART temperatures, sensor_updated_at now records the first read's UTC time. last_status_frame_epoch records the decode time. They can differ, so an installed-reader test that requires exact equality cannot qualify this candidate. Independently check both ages, their order, actual thermal inputs and the fan response. A failed or expired association cannot renew the temperature. With automatic cooling enabled it requests maximum cooling and reports a fault until a fresh valid UART temperature arrives. Existing clock-loss handling takes priority.

Run `lua scripts/test-fan-loss.lua` under Lua 5.1 from the repository root. These checks exercise scripted control and read timings. They do not test electronics, physical fan response or throughput.
