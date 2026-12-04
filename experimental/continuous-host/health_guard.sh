#!/bin/sh
# Bounded-test gate. Reasserts known PWM high and checks fresh tach/PMBus cache.
set -eu
phase=${1:-runtime}
case "$phase" in runtime|preflight) ;; *) exit 2;; esac
fan=${G1_FAN_HIGH_CHECK:?pinned fan-high helper required}
tach=${G1_TACH_FILE:-/tmp/custom-fan-rpm.txt}
rail=${G1_RAIL_FILE:-/tmp/g1-rail-telemetry.json}
test -x "$fan" && test -r "$tach"
"$fan" >/dev/null
IFS= read -r line < "$tach"
now_tach=$(date +%s)
printf '%s\n' "$line" | awk -v now="$now_tach" '
  NF==9 && $1~/^[0-9]+$/ && now>=$1 && now-$1<=12 &&
  $2>=1000 && $3>=1000 && $4>=1000 && $5>=1000 {ok=1}
  END {exit !ok}
'
if test "$phase" = preflight; then
  test -r "$rail"
  raw=$(cat "$rail")
  now_rail=$(date +%s)
  updated=$(printf '%s' "$raw" | jsonfilter -e '@.updated_epoch')
  ok=$(printf '%s' "$raw" | jsonfilter -e '@.ok')
  core=$(printf '%s' "$raw" | jsonfilter -e '@.rails.core.vout_mv')
  case "$updated" in ''|*[!0-9]*) exit 1;; esac
  case "$core" in ''|*[!0-9]*) exit 1;; esac
  test "$ok" = true
  test "$now_rail" -ge "$updated"
  test $((now_rail-updated)) -le 45
  test "$core" -ge 950 && test "$core" -le 1150
fi
