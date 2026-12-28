#!/usr/bin/env bash
# Native components only. No target execution, installation, firmware image or network.
set -euo pipefail
umask 077
export LC_ALL=C TZ=UTC GIT_NO_LAZY_FETCH=1 GIT_ALLOW_PROTOCOL=
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "${1:?usage: rebuild.sh FIRMWARE_REPOSITORY NEW_OUTPUT_DIRECTORY [stable|beta|native|power|all]}" && pwd)
mkdir -- "${2:?new output directory required}"
out=$(cd "$2" && pwd)
mode=${3:-stable}
arm=${ARM_CC:-arm-none-linux-gnueabihf-gcc}
musl=${MUSL_CC:-arm-openwrt-linux-muslgnueabi-gcc}
stable=511c6d910a1bac8ce340ee593359044ecb533050
beta=505e656360fd9370d91e43a922d2f3f40772a3e6
native=3885d64cc4be2a4d3257bdfa58ff4b61a4b4ebef
power=c9423538643d7c9632fd5e384cc3c5ccac10e548
extract() {
    local dst=$1 commit=$2 path=$3
    mkdir -p "$out/source/$dst"
    git -C "$repo" archive --format=tar "$commit" -- "$path" | tar -xf - -C "$out/source/$dst"
    printf '%s %s\n' "$commit" "$dst" >>"$out/revisions"
}
compiler() {
    local cc=$1 ver=$2 target=$3
    test "$("$cc" -dumpfullversion)" = "$ver" && test "$("$cc" -dumpmachine)" = "$target" ||
        { echo "Expected $target GCC $ver" >&2; exit 1; }
    "$cc" --version | head -n 1
}
helpers() {
    local label=$1 revision=$2
    extract "$label" "$revision" src/miner/native
    mkdir "$out/$label"
    for h in custom-mcu-loader custom-mcu-read g1-railmon custom-fantach custom-pwmctl; do
        "$arm" -O2 -static -s -Wall -Wextra -Werror -o "$out/$label/$h" "$out/source/$label/src/miner/native/$h.c"
    done
}
case "$mode" in
    stable|beta|native|all) compiler "$arm" 15.2.1 arm-none-linux-gnueabihf ;;
    power) ;;
    *) echo "Unsupported component" >&2; exit 64 ;;
esac
if [[ $mode == stable || $mode == all ]]; then helpers stable "$stable"; fi
if [[ $mode == beta || $mode == all ]]; then helpers beta "$beta"; fi
if [[ $mode == native || $mode == all ]]; then
    extract native "$native" experimental/native-tuned-host
    (cd "$out/source/native/experimental/native-tuned-host"
    for r in r32 r39; do
        CC="$arm" sh build.sh "$out/$r" "$r"
        cmp "${r^^}.sha256" "$out/$r/SHA256SUMS"
    done)
fi
if [[ $mode == power || $mode == all ]]; then
    extract power "$power" src/standby
    export STAGING_DIR="${STAGING_DIR:-$out/source/power}"
    compiler "$musl" 14.3.0 arm-openwrt-linux-muslgnueabi
    (cd "$out/source/power/src/standby"
    "$musl" -std=gnu11 -Os -static -s -Wall -Wextra -Werror pmbus.c g1ctl.c -o g1ctl
    sh package/make.sh
    mkdir "$out/power"
    cp -R package/root package/g1cycle package/install.sh "$out/power/"
    (cd "$out/power"; sha256sum -c "$out/source/power/src/standby/package/SHA256SUMS"))
fi
(cd "$out"
find . -path ./source -prune -o -type f ! -name SHA256SUMS ! -name revisions -print0 | sort -z | xargs -0 sha256sum >SHA256SUMS
awk -v mode="$mode" 'mode=="all" || (mode=="native" && $2 ~ /^\.\/r(32|39)\//) || $2 ~ ("^[.]/" mode "/")' "$here/expected.sha256" >expected
cmp expected SHA256SUMS
sha256sum -c expected)
