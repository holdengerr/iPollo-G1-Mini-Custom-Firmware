#!/usr/bin/env bash
# Build components from this checkout and compare them with tools/build.expected.sha256.
# Usage: tools/build.sh COMPONENT NEW_OUTPUT_DIR     COMPONENT: helpers | native | power | custom | all
# Builds files only. It never installs, deploys or contacts a miner.
set -euo pipefail
export LC_ALL=C TZ=UTC
here=$(cd "$(dirname "$0")" && pwd); root=$(dirname "$here")
what=${1:?component}; mkdir -- "${2:?new output directory}"; out=$(cd "$2" && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
arm=${ARM_CC:-arm-none-linux-gnueabihf-gcc}
need() { # compiler version target
    [ "$("$1" -dumpfullversion) $("$1" -dumpmachine)" = "$2 $3" ] || { echo "$1 is not $3 GCC $2" >&2; exit 1; }
}
helpers() {
    need "$arm" 15.2.1 arm-none-linux-gnueabihf; mkdir "$out/helpers"
    for h in custom-mcu-loader custom-mcu-read g1-railmon custom-fantach custom-pwmctl; do
        "$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/helpers/$h" "$root/src/miner/native/$h.c"
    done
}
native() {
    need "$arm" 15.2.1 arm-none-linux-gnueabihf
    for r in r32 r39; do (cd "$root/experimental/native-tuned-host"; CC="$arm" sh build.sh "$out/native-$r" "$r"; cmp "${r^^}.sha256" "$out/native-$r/SHA256SUMS"; rm "$out/native-$r/SHA256SUMS"); done
}
power() {
    musl=${MUSL_CC:-arm-openwrt-linux-muslgnueabi-gcc}; need "$musl" 14.3.0 arm-openwrt-linux-muslgnueabi
    cp -R "$root/src/standby" "$work/standby"
    (cd "$work/standby"; STAGING_DIR="${STAGING_DIR:-$work}" "$musl" -std=gnu11 -Os -static -s -Wall -Wextra -Werror pmbus.c g1ctl.c -o g1ctl; sh package/make.sh
     mkdir "$out/power"; cp -R package/root package/g1cycle package/install.sh "$out/power/")
}
custom() { # the script itself verifies the controller, pair and ARM host hashes
    need "$arm" 15.2.1 arm-none-linux-gnueabihf
    cp -R "$root/experimental/custom-g22-r41" "$work/r41"; mkdir "$out/custom"
    (cd "$work/r41"; sha256sum --quiet -c SHA256SUMS
     python3 -B rebuild.py g22 "$work/g22"; CC=$(realpath "$(command -v "$arm")") python3 -B rebuild.py arm "$work/armout" "$work/g22"
     cp "$work/g22/mining.review.elf" "$work/g22/pair.review" "$work/armout/arm.review" "$out/custom/")
}
case $what in helpers|native|power|custom) $what ;; all) helpers; native; power; custom ;; *) echo "unknown component $what" >&2; exit 64 ;; esac
cd "$out"
find . -type f ! -name SHA256SUMS -printf '%P\n' | sort | xargs -d '\n' sha256sum > "$work/sums"; cp "$work/sums" SHA256SUMS
awk '!/^#/{print $1"  "$2}' "$here/build.expected.sha256" | { if [ "$what" = all ]; then cat; else grep "  $what[/-]"; fi; } > "$work/expected"
diff "$work/expected" SHA256SUMS && echo "All $(wc -l < SHA256SUMS) files match the recorded hashes."
