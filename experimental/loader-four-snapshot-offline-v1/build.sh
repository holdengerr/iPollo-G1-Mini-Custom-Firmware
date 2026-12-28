#!/bin/sh
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(CDPATH= cd -- "$here/../.." && pwd)
out="$here/.build"
arm=${ARM_CC:-arm-none-linux-gnueabihf-gcc}
base="$repo/experimental/fixtures/custom-mcu-loader-v1.2.1.c"
base_source_sha=19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91
base_binary_sha=b0c92ad684cdf2f1c5832e2ec37a781940ecc9bb660672fc31e5072b4a54189b
four_source_sha=8b2c7bcf7635192f8c7bd8925b0840f42a00357f5fa3d12540d71f1339c402f5
four_binary_sha=62eb76abdfef5eb088a8abbe990063e80c7870ccd216b1f29927946c71912187

actual=$(sha256sum "$base" | cut -d ' ' -f 1)
[ "$actual" = "$base_source_sha" ] || { echo "tracked loader source changed" >&2; exit 1; }
actual=$(sha256sum "$here/custom-mcu-loader-four-v1.c" | cut -d ' ' -f 1)
[ "$actual" = "$four_source_sha" ] || { echo "four-snapshot source changed" >&2; exit 1; }
command -v "$arm" >/dev/null 2>&1 || { echo "set ARM_CC to the pinned ARM GNU 15.2 compiler" >&2; exit 1; }
command -v qemu-arm >/dev/null 2>&1 || { echo "qemu-arm is required for the ARM fake-I2C test" >&2; exit 1; }
mkdir -p "$out"
"$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/source-rebuild.arm" "$base"
actual=$(sha256sum "$out/source-rebuild.arm" | cut -d ' ' -f 1)
[ "$actual" = "$base_binary_sha" ] || { echo "original ARM binary differs from pin" >&2; exit 1; }
"$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/custom-mcu-loader-four-v1.arm" "$here/custom-mcu-loader-four-v1.c"
actual=$(sha256sum "$out/custom-mcu-loader-four-v1.arm" | cut -d ' ' -f 1)
[ "$actual" = "$four_binary_sha" ] || { echo "four-snapshot ARM binary differs from pin" >&2; exit 1; }
cd "$here"
ARM_CC="$arm" python3 -B -m unittest -v test_four
sha256sum -c SHA256SUMS
sha256sum "$out/source-rebuild.arm" "$out/custom-mcu-loader-four-v1.arm"
