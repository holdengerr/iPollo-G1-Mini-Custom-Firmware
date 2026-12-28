#!/bin/sh
set -eu
out=$1
extra=
case ${2:-r11b} in
 r11b) duration=130000; base=g1-native-graphs11 ;;
 r12) duration=230000; base=g1-native-window2 ;;
 r32) duration=210000; base=g1-native-recovery; extra="-DMATCHED_RUN -DPHASE_RUN -DREPLACE_RUN -DRECOVERY_RUN" ;;
 r39) duration=210000; base=g1-native-work; extra="-DMATCHED_RUN -DPHASE_RUN -DREPLACE_RUN -DRECOVERY_RUN -DWORK_CAPTURE" ;;
 r30) duration=210000; base=g1-native-replace; extra="-DMATCHED_RUN -DPHASE_RUN -DREPLACE_RUN" ;;
 r24) duration=210000; base=g1-native-phase; extra="-DMATCHED_RUN -DPHASE_RUN" ;;
 r22) duration=210000; base=g1-native-matched; extra=-DMATCHED_RUN ;;
 *) exit 64 ;;
esac
mkdir "$out"
set -- "${CC:-arm-none-linux-gnueabihf-gcc}" -std=c11 -O2 -Wall -Wextra -Werror -static -pthread -s
"$@" $extra -DTUNED_PILOT -DGRAPH_WINDOW -DGRAPH_DURATION_MS="$duration" main.c archive.c pool.c wire.c proof_ledger.c pool_parser.c protocol_wire.c receipts.c pool_connect.c pool_settings.c proof_math_lane_agnostic.c -o "$out/g1-tuned"
if [ "$base" = g1-native-replace ]; then "$@" -DREPLACE_RUN phase.c -o "$out/g1-phase"; fi
if [ "$base" = g1-native-phase ]; then "$@" phase.c -o "$out/g1-phase"; fi
"$@" $extra service_probe.c -o "$out/g1-tuned-probe"
sed -e 's|/usr/bin/g1-tuned|/tmp/'"$base"'/g1-tuned|g' -e 's|/etc/g1m/approval/|/var/run/g1-tuned/|g' -e 's|/var/lib/g1-native/runs|/var/run/g1-tuned/runs|g' service >"$out/g1-tuned-service"
sed 's|/usr/bin/g1-tuned|/tmp/'"$base"'/g1-tuned|g' tuned.owner >"$out/tuned.owner"
if [ "$base" = g1-native-recovery ] || [ "$base" = g1-native-work ]; then
        sed -i '/active:12)/c\        active:15)\n            echo "$pid $6 ${13} ${14} ${15} ${12}" >>"$D/recoveries" || return 1' "$out/g1-tuned-service"
        grep -q 'active:15)' "$out/g1-tuned-service"
fi
chmod 700 "$out/g1-tuned-service"
sh -n "$out/g1-tuned-service"
(cd "$out" && sha256sum g1-* tuned.owner >SHA256SUMS)
