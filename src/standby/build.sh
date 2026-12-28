#!/bin/sh
# Usage: CC=arm-openwrt-linux-muslgnueabi-gcc ./build.sh    Runs the bus test natively, then builds g1ctl.
set -eu
cd "$(dirname "$0")"
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
gcc -std=c11 -Wall -Wextra -g -fsanitize=address,undefined pmbus.c test_pmbus.c -o "$t/test" && "$t/test"
STAGING_DIR="${STAGING_DIR:-$t}" "${CC:?set CC to the ARM compiler}" -std=gnu11 -Os -static -s -Wall -Wextra -Werror pmbus.c g1ctl.c -o g1ctl
sha256sum g1ctl
