#!/bin/sh
set -eu
out=$1
mkdir "$out"
set -- "${CC:-arm-none-linux-gnueabihf-gcc}" -std=c11 -O2 -Wall -Wextra -Werror -static -pthread -s
"$@" -DTUNED_PILOT -DGRAPH_WINDOW main.c archive.c pool.c wire.c proof_ledger.c pool_parser.c protocol_wire.c receipts.c pool_connect.c pool_settings.c proof_math_lane_agnostic.c -o "$out/g1-tuned"
"$@" service_probe.c -o "$out/g1-tuned-probe"
sed -e 's|/usr/bin/g1-tuned|/tmp/g1-native-graphs11/g1-tuned|g' -e 's|/etc/g1m/approval/|/var/run/g1-tuned/|g' -e 's|/var/lib/g1-native/runs|/var/run/g1-tuned/runs|g' service >"$out/g1-tuned-service"
sed 's|/usr/bin/g1-tuned|/tmp/g1-native-graphs11/g1-tuned|g' tuned.owner >"$out/tuned.owner"
chmod 700 "$out/g1-tuned-service"
sh -n "$out/g1-tuned-service"
(cd "$out" && sha256sum g1-* tuned.owner >SHA256SUMS)
