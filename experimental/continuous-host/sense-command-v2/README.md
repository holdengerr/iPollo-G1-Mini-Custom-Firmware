# Experimental G22 telemetry reader

This Linux host component consumes the project sensor RAM layout. It is excluded from automatic installation. Its caller must supply a single serialized owner, a selected and exclusively held descriptor, an independently established reset epoch and session, a zero-initialized state per session and an absolute CLOCK_MONOTONIC deadline bounded by protection expiry. A fault latches. A prime result supplies no usable new sample. No hardware invocation is included.

The second sequence bracket exchanges the phase and command read positions. Repeating the preceding response at both command reads now exposes a high fault bit on the second pass. Valid equal phase and count values remain supported. This covers one specific stale response pattern. It cannot detect arbitrary cached data. See [the physical observation and offline reproduction](https://github.com/holdengerr/iPollo-G1-Mini-Research/blob/7ccb34196f36cb492a5afbd4fd74baba5794b905/docs/hardware/sd-cooling/command-freshness.md).

Run the redirected test on Linux from this directory. All transport operations in check.c use test functions.

    gcc -std=c11 -O2 -Wall -Wextra -Werror check.c -o /tmp/g1-sense-check
    /tmp/g1-sense-check

The production translation unit is sense_host.c. The test includes it directly. Do not link the test into a device build. No physical qualification or claim of operating temperature calibration is implied.
