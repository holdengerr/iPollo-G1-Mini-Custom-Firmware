#!/bin/sh
# One V4-custody original-only restore after an offline hour-receipt plan is pinned.
# No candidate transfer, retry, or arbitrary I2C access.
set -eu
umask 077
set -C
export LC_ALL=C
stop() { printf 'RECOVERY HOLD: %s\n' "$1" >&2; exit 21; }
pin() { actual=$(sha256sum "$1") && [ "${actual%% *}" = "$2" ]; }
number() { case "$1" in ''|*[!0-9]*|0*) return 1;; esac; }
[ "$#" = 4 ] || stop 'use: recovery-script PRIVATE_STAGE ORIGINAL_ROOT TARGET_MANIFEST_SHA PLAN_SHA'
D=$1 B=$2 TARGET_PIN=$3 PLAN_PIN=$4
case "$D:$B" in /tmp/*:/tmp/*) ;; *) stop 'unexpected stage path';; esac
[ "$(id -u)" = 0 ] && [ "$(awk '$2=="/tmp"{print $3}' /proc/mounts)" = tmpfs ] || stop 'root tmpfs required'
for root in "$D" "$D/hour-attempt" "$B"; do
    [ "$(readlink -f "$root")" = "$root" ] &&
        [ "$(ls -ldn "$root" | awk '{print $1,$3,$4}')" = 'drwx------ 0 0' ] || stop 'private stage/restoration path changed'
done
pin "$D/SHA256SUMS" "$TARGET_PIN" && (cd "$D" && sha256sum -c SHA256SUMS) >/dev/null || stop 'candidate stage pin differs'
pin "$D/RECOVERY.sha256" "$PLAN_PIN" &&
    (cd "$D/hour-attempt" && sha256sum -c ../RECOVERY.sha256) >/dev/null || stop 'hour attempt or plan pin differs'
expected=$(awk '$2!="../RECOVERY.meta" && $2!="../stop-attempted" && $2!="../fan-high-reviewed" {print $2}' "$D/RECOVERY.sha256" | sort)
seen=$(cd "$D/hour-attempt" && find . -type f | sed 's#^./##' | sort)
[ "$expected" = "$seen" ] || stop 'hour attempt receipt set differs'
set -- $(cat "$D/RECOVERY.meta")
[ "$#" -ge 9 ] && [ "$1" = G1_HOUR_ORIGINAL_RECOVERY_V1 ] || stop 'recovery plan format differs'
BOOT=$2 HOST=$3 LOCK_DEV=$4 LOCK_INODE=$5 TACH_PID=$6 TACH_BIRTH=$7 SCENARIO=$8 WRAPPER_EXIT=$9
shift 9
RETIRED="$*"
for value in "$LOCK_DEV" "$LOCK_INODE" "$TACH_PID" "$TACH_BIRTH" $RETIRED; do number "$value" || stop 'invalid numeric custody identity'; done
case "$SCENARIO:$WRAPPER_EXIT" in
    pretransfer_retired:1|pretransfer_retired:20|posttransfer_error:1|posttransfer_error:20|posttransfer_complete:0|posttransfer_timeout:0|posttransfer_timeout:1|posttransfer_timeout:20) ;;
    *) stop 'unexpected recovery disposition';;
esac
if [ "$SCENARIO" = pretransfer_retired ]; then
    [ ! -e "$D/hour-attempt/loader.actor" ] || stop 'pretransfer plan includes loader'
else
    [ -f "$D/hour-attempt/loader.actor" ] || stop 'posttransfer plan lacks loader'
fi
pin "$B/SHA256SUMS" b7de56bb94ef2316a42cd636c44d7242af614fe7a4747f741f10e781ae01f0d1 &&
    (cd "$B" && sha256sum -c SHA256SUMS) >/dev/null || stop 'original restore manifest differs'
O="$B/original"
for file in Mini-G22.bin Mini-G22.txt Mini-G22-Loader.bin Mini-G22-Loader.txt; do
    [ -f "$O/$file" ] && [ ! -L "$O/$file" ] || stop 'original image set incomplete'
done
pin "$O/Mini-G22.bin" 6ac8f005878f84bc68f6e17f19d60e1f840aad8033802ae61cce67686505431d &&
pin "$O/Mini-G22.txt" 31abaae0a366ab341d844498d8cf7da131d8b91987352a82723d0a1e02ea9fe3 &&
pin "$O/Mini-G22-Loader.bin" edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1 &&
pin "$O/Mini-G22-Loader.txt" 74cce19f8adcc907975ef97534db898034fdcd6d7e9ebf352a513338496a848f || stop 'original image identity differs'
pin /usr/bin/custom-mcu-loader b0c92ad684cdf2f1c5832e2ec37a781940ecc9bb660672fc31e5072b4a54189b &&
pin /etc/init.d/custom-miner deff69799c8c334890c19064ee76537f9b6b117f49b07346e29d207428b1cc87 &&
pin /usr/bin/custom-grin-miner.lua 5908f0639cdc238981d08419ae08f1957d96ba04cf6c380143aa72753941efca &&
pin /usr/bin/g1m-miner-supervisor 9423213311efbbe0375976476b1aeaeceddaa396a6dc9efb03a3d2f30362ea40 &&
pin /usr/bin/g1-railmon e487340bc5c9747c8f64f9cbcf49776c0ab0a0b3d204f9bf79502c26bed51063 &&
pin /www/custom-miner-profile.json f286e2be0b0c4c45cc3a7b1e1c80c32febb63a1c74095e2f6fdd7aa9140975fe || stop 'original service asset/profile differs'
[ ! -e /tmp/custom-grin-miner.lua ] && [ ! -L /tmp/custom-grin-miner.lua ] || stop 'temporary Lua override exists'
A="$D/tools/actor"; C="$D/tools/census"; CLASSIFY="$D/tools/classify_census.awk"; LOCK=/tmp/g1m-mcu-i2c.lock
pin "$A" 35121dbaeb03f120d632f235f09e3a50a2a637a57cb0a4c3d0a8d7f855e39293 &&
pin "$C" 8e8492821523aa77d936c68568d68feaa84536ac04532396a9ac26c96b954530 &&
pin "$CLASSIFY" 9cdeab6f6fdcb8ab25168664d59c267e71dcf37a03cce08a26cc6ac20236fd6d &&
pin "$D/tools/lock-identity" 05112804c5449a93e7858a56aeb0631ba3d6750367def15fb9b7a6fef37372a6 || stop 'V4 custody tool differs'
R="$D/original-recovery-hour-v1"
began=$("$A" --clock); number "$began" || stop 'invalid recovery clock'
cutoff=$((began+70000000000))
health() {
    [ "$(cat /proc/sys/kernel/hostname)" = "$HOST" ] &&
        [ "$(cat /proc/sys/kernel/random/boot_id)" = "$BOOT" ] || stop 'target or boot changed'
    [ "$(cat "$D/stop-attempted")" = "$BOOT" ] &&
        [ "$(cat "$D/fan-high-reviewed")" = "$BOOT" ] || stop 'prior stop/fan receipt absent'
    for pid in $RETIRED; do [ ! -e "/proc/$pid/stat" ] || stop 'retired candidate PID is present'; done
    "$D/tools/lock-identity" "$LOCK" "$LOCK_DEV" "$LOCK_INODE" || stop 'I2C lock identity changed'
    pin "/proc/$TACH_PID/exe" 859930671fb670d624f329bd057acd7522dca40e62af5b7389a0982acf6edbbc || stop 'tach executable changed'
    awk -v birth="$TACH_BIRTH" '{s=$0;sub(/^.*\) /,"",s);split(s,a," ");exit !(a[20]==birth && a[1] ~ /^[RSI]$/)}' "/proc/$TACH_PID/stat" || stop 'tach generation changed'
    IFS= read -r sample < /tmp/custom-fan-rpm.txt || stop 'tach missing'
    printf '%s\n' "$sample" | awk -v now="$(date +%s)" 'NF==9 && now>=$1 && now-$1<=12 && $2>=1000 && $3>=1000 && $4>=1000 && $5>=1000 {ok=1} END{exit !ok}' || stop 'tach stale/low'
    observed=$("$A" --clock)
    number "$observed" && [ "$observed" -ge "$began" ] && [ "$observed" -lt "$cutoff" ] || stop 'recovery deadline expired'
}
bounded() {
    label=$1 budget=$2; shift 2
    health
    limit=$((observed+budget)); [ "$limit" -le "$cutoff" ] || limit=$cutoff
    rc=0
    "$A" "$limit" "$@" </dev/null >"$R/$label.stdout" 2>"$R/$label.stderr" 3>"$R/$label.actor" || rc=$?
    echo "$rc" >"$R/$label.exit"
    [ "$rc" -lt 124 ] && grep -Eq "^reaped=1 retired_ns=[0-9]+ native_exit=$rc expired=0$" "$R/$label.actor" || stop "$label retirement unqualified"
    reaped_pid=$(awk 'NR==1 && $1~/^pid=[1-9][0-9]*$/ {sub(/^pid=/,"",$1);print $1}' "$R/$label.actor")
    number "$reaped_pid" || stop "$label PID receipt missing"
    RETIRED="$RETIRED $reaped_pid"
}
quiet() {
    phase=$1
    bounded "$phase" 3000000000 "$C" --target "$BOOT" $RETIRED
    [ ! -s "$R/$phase.stderr" ] || stop "$phase custody stderr"
    awk -v boot="$BOOT" -v native_status="$rc" -f "$CLASSIFY" "$R/$phase.stdout" >"$R/$phase.qualified" || stop "$phase V4 custody unqualified"
    health
}
health
free=$(df -Pk /tmp | awk 'NR==2{print $4}')
number "$free" && [ "$free" -ge 1400 ] || stop 'original recovery reserve lost'
mkdir -m 700 "$R" || stop 'original recovery already attempted'
printf '%s\n' "$BOOT" >"$R/one-original-mcu-recovery-attempted"
printf '%s\n' "$SCENARIO" >"$R/closeout-scenario.txt"
quiet pre-original-first
quiet pre-original-second
bounded original-loader 30000000000 /usr/bin/custom-mcu-loader --bus 0 --load --force-load \
    --firmware-dir "$O" --reset-delay-ms 200 --probe-window-ms 0 --reopen-after-reset --stock-write-compat
[ "$rc" = 0 ] || stop 'original loader native failure'
quartet='app_code=0xffbefa6b app_data=0x2ec733c1 loader_code=0x5f3eb671 loader_data=0xfe5b9c7a'
for prefix in expected 'crc want' 'crc live'; do
    [ "$(grep -Fxc "$prefix $quartet" "$R/original-loader.stdout")" = 1 ] || stop 'original CRC differs'
done
[ "$(grep -Fxc 'mcu-loader bus=0 stage=verify result=ok' "$R/original-loader.stderr")" = 1 ] || stop 'original bus-0 verify absent'
quiet after-original-loader
bounded recovered-witness 3000000000 "$D/tools/witness-read-once" "$BOOT"
[ "$rc" = 0 ] && [ ! -s "$R/recovered-witness.stderr" ] &&
    [ "$(grep -Fxc 'witness_read_value register=0x4f000208 value=0x5f3eb671' "$R/recovered-witness.stdout")" = 1 ] || stop 'independent original read unqualified'
quiet after-original-witness
echo "$BOOT" >"$R/original-mcu-recovered"
health
echo "$BOOT" >"$R/stock-service-resume-attempted"
export CUSTOM_MCU_INIT=0
bounded original-service 10000000000 /etc/init.d/custom-miner start
unset CUSTOM_MCU_INIT
[ "$rc" = 0 ] && [ "$(cat /proc/sys/kernel/random/boot_id)" = "$BOOT" ] || stop 'stock service start failed'
echo "$BOOT" >"$R/stock-service-resumed"
printf 'genuine_original_mcu_and_service_start_verified=yes\n'
