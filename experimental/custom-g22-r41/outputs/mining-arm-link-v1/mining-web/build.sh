#!/bin/sh
# Build a new filesystem overlay. No installation or device access.
set -eu
[ "$#" = 1 ] && [ ! -e "$1" ] || { echo "Specify a new output directory" >&2; exit 2; }
out=$(realpath -m "$1")
cd "$(dirname "$0")"
mkdir "$out"
mkdir -p "$out/www/cgi-bin" "$out/www/g1-native" "$out/usr/share/g1-native" "$out/usr/bin"
mkdir -p -m 0700 "$out/etc/g1m/proposals"
sh -n g1-native.cgi
install -m 0755 g1-native.cgi "$out/www/cgi-bin/g1-native"
install -m 0644 dashboard.html "$out/usr/share/g1-native/"
install -m 0644 dashboard.css dashboard.js font.css OFL.txt "$out/www/g1-native/"
cc=${CC:-../../../tools/arm-gnu/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-linux-gnueabihf/bin/arm-none-linux-gnueabihf-gcc}
"$cc" -O2 -Wall -Wextra -Werror -static -I../campaign-pool-adapter-v1 ../standby-v1/pool_settings.c ../standby-v1/pool_propose.c -o "$out/usr/bin/g1-pool-propose"
"$cc" -O2 -Wall -Wextra -Werror -static graphs.c -o "$out/usr/bin/g1-graphs"
