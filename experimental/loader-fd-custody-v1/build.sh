#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../.." && pwd)
out="$here/.build"
arm=${ARM_CC:-arm-none-linux-gnueabihf-gcc}
base="$repo/experimental/fixtures/custom-mcu-loader-v1.2.1.c"
base_source_sha=19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91
base_binary_sha=b0c92ad684cdf2f1c5832e2ec37a781940ecc9bb660672fc31e5072b4a54189b
actual=$(sha256sum "$base" | cut -d ' ' -f 1)
[ "$actual" = "$base_source_sha" ] || { echo "tracked original source changed" >&2; exit 1; }
command -v "$arm" >/dev/null 2>&1 || { echo "set ARM_CC to the 15.2.rel1 arm-none-linux-gnueabihf-gcc" >&2; exit 1; }
mkdir -p "$out"
"$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/source-rebuild.arm" "$base"
actual=$(sha256sum "$out/source-rebuild.arm" | cut -d ' ' -f 1)
[ "$actual" = "$base_binary_sha" ] || { echo "original ARM binary does not match pin" >&2; exit 1; }
"$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/loader-fd-v3.arm" "$here/custom-mcu-loader-fd-v3.c"
cd "$here"
python3 -B -m unittest -q test_loader_fd
sha256sum "$out/source-rebuild.arm" "$out/loader-fd-v3.arm"
