#!/bin/sh
set -eu
cd "$(dirname "$0")"
: "${G1_ARM_PREFIX:=arm-linux-gnueabihf-}"
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static proof_gate.c proof_math.c -o proof_gate.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static proof_gate.c proof_math_lane_agnostic.c -o proof_gate_lane_agnostic.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static tcp_relay.c -o tcp_relay.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static tcp_relay_hour.c -o tcp_relay_hour.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static tcp_relay_hour_compact.c -o tcp_relay_hour_compact.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static hour_window_supervisor.c -o hour_window_supervisor.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static fan_high_check.c -o fan_high_check.arm
"${G1_ARM_PREFIX}gcc" -std=c11 -O2 -Wall -Wextra -Werror -static bounded_reader.c -o bounded_reader.arm
