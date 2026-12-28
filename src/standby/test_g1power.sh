#!/bin/sh
# test_g1power.sh core|handoff|api, or no argument for all three at once.
# Control-flow test of g1power and the web API with stand-ins for g1ctl, the miner and rc scripts. Linux, no hardware.
set -eu
if [ $# = 0 ]; then for x in core handoff api; do sh "$0" $x >/tmp/tg1.$$.$x 2>&1 & done; wait; tail -n 4 /tmp/tg1.$$.*; n=$(cat /tmp/tg1.$$.* | grep -c '^PASS'); rm -f /tmp/tg1.$$.*; [ "$n" = 3 ]; exit; fi
here=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); trap 'pkill -f "$T/" 2>/dev/null || true; rm -rf "$T"' EXIT
mkdir -p $T/bin $T/etc $T/tmp/g1m-admin-sessions
cat > $T/bin/g1ctl <<S
#!/bin/sh
j() { echo "{\"state\":\"\$1\",\"g22_in_reset\":\${2:-false}}" >$T/tmp/g1-power.json; }
echo "\$*" >>$T/calls
case "\$1" in
known) [ ! -f $T/unknown ] ;; load|core-up) [ ! -f $T/bad ] && rm -f $T/unknown ;; fan) ;;
standby) trap 'if [ -f $T/crash ]; then j FAULT; else j STARTING; fi; exit 0' TERM
  j STOPPING; sleep 0.3; j COOLING_DOWN; sleep 1; j STANDBY true; [ -f $T/die ] && exit 1; while :; do sleep 0.1; done ;;
esac
S
cat > $T/bin/miner <<S
#!/bin/sh
case "\$1" in start) touch $T/mining ;; stop) rm -f $T/mining ;; esac
echo "miner \$1" >>$T/calls
S
printf '#!/bin/sh\necho "rc $1" >>%s/calls\n' $T > $T/bin/rc
chmod +x $T/bin/*
sed -e "s/bound 60 /bound 3 /; s/bound 20 /bound 3 /; s#/tmp/g1#$T/tmp/g1#g; s#/tmp/custom-miner#$T/tmp/custom-miner#; s#/etc/init.d/custom-miner \(start\|stop\)#$T/bin/miner \1#g; s#/etc/init.d/custom-miner#$T/bin/rc#g; s#/usr/bin/custom-fantach#true#; s#^mining() .*#mining() { [ -f $T/mining ]; }#; s#/usr/bin/g1ctl#$T/bin/g1ctl#; s#/etc/g1power.conf#$T/etc/conf#" $here/g1power > $T/bin/g1power
sed -e "s#/usr/bin/g1power#$T/bin/g1power#; s#/tmp/g1m-admin#$T/tmp/g1m-admin#" $here/../package/root/www/cgi-bin/g1-power > $T/bin/api
chmod +x $T/bin/*; P=$T/bin/g1power; : >$T/calls
is() { case "$($P status)" in *"\"state\":\"$1\""*) ;; *) echo "FAIL want $1: $($P status)"; cat $T/tmp/g1-power.log; exit 1 ;; esac; }
case $1 in
core)
is IDLE; $P start >/dev/null; is MINING
$P stop >/dev/null; sleep 1.5; is STANDBY; $P start >/dev/null; is MINING
$P restart >/dev/null; is MINING; grep -q "standby 1060 .* hold" $T/calls
$P stop >/dev/null; sleep 1.5; $P restart >/dev/null; is MINING
$P stop >/dev/null & sleep 0.3; [ "$($P start)" = busy ]; wait; sleep 1.5; is STANDBY
kill -9 "$(cat $T/tmp/g1-power.pid)"; sleep 0.3; is FAULT                   # supervisor lost
touch $T/bad; echo '{"state":"FAULT"}' >$T/tmp/g1-power.json; ! $P start >/dev/null; is FAULT; [ ! -f $T/mining ]
rm $T/bad; $P start >/dev/null; is MINING; grep -q core-up $T/calls            # verified recovery first
$P stop >/dev/null; sleep 1.5; touch $T/crash; ! $P start >/dev/null; is FAULT; [ ! -f $T/mining ]; rm $T/crash; $P start >/dev/null; is MINING
$P startup standby >/dev/null; tail -1 $T/calls | grep -q "rc disable"; rm $T/mining $T/tmp/g1-power.json; touch $T/unknown
$P boot >/dev/null; sleep 1.5; is STANDBY; $P startup mining >/dev/null; [ "$($P startup)" = mining ]; ! $P startup junk
;;
handoff)
$P start >/dev/null
# release: a verified, held ASIC and no miner start. Then back, and start again from RELEASED.
n=$(grep -c "miner start" $T/calls); $P release >/dev/null; is RELEASED; [ "$(grep -c "miner start" $T/calls)" = "$n" ]; [ ! -f $T/mining ]
$P release >/dev/null; is RELEASED; $P stop >/dev/null; sleep 1.5; is STANDBY; $P release >/dev/null; $P start >/dev/null; is MINING
S=$(sed -n 's/^STATS=\([^ ]*\).*/\1/p' $P); echo old >$S                      # the last miner's statistics must not outlive it
$P release >/dev/null; is RELEASED; [ ! -f $T/mining ]; [ ! -e $S ]; echo old >$S; $P start >/dev/null; is MINING; [ ! -e $S ]       # straight from mining
# owner: another miner until reboot, only from standby, only well-formed
sed "s#miner \$1#native \$1#" $T/bin/miner >$T/bin/native; chmod +x $T/bin/native
printf 'OWNER=native\nMINER_START="%s start"\nMINER_STOP="%s stop"\nMINER_PROC=x\n' $T/bin/native $T/bin/native >$T/own
! $P owner $T/own >/dev/null; $P stop >/dev/null; sleep 1.5; is STANDBY
{ cat $T/own; echo 'X=$(id)'; } >$T/bad.own; ! $P owner $T/bad.own >/dev/null; [ "$($P owner)" = original ]
$P owner $T/own >/dev/null; [ "$($P owner)" = native ]; is STANDBY; n=$(grep -c "miner start" $T/calls)
$P start >/dev/null; is MINING; tail -3 $T/calls | grep -q "native start"; [ "$(grep -c "miner start" $T/calls)" = "$n" ]
$P stop >/dev/null; sleep 1.5; is STANDBY; grep -q "native stop" $T/calls
touch $T/mining; is STANDBY; ! $P start >/dev/null; is STANDBY; rm $T/mining       # an old miner process that outlived its stop is not mining
$P startup standby >/dev/null; tail -1 $T/calls | grep -q "rc disable"; $P startup mining >/dev/null
printf '#!/bin/sh\nsleep 90\n' >$T/bin/native; a=$(date +%s); ! $P start >/dev/null 2>&1; is FAULT; [ $(($(date +%s) - a)) -lt 20 ]     # hook that hangs
$P stop >/dev/null; sleep 1.5; is STANDBY; $P owner original >/dev/null; [ "$($P owner)" = original ]
;;
api)
$P start >/dev/null; $P stop >/dev/null; sleep 1.5
api() { REQUEST_METHOD=$1 HTTP_COOKIE="$2" CONTENT_LENGTH=${#3} $T/bin/api <<X
$3
X
}
api GET "" "" | grep -q '"api":1,"state":"STANDBY"'
api POST "" action=start | grep -q "Status: 401"
date +%s >$T/tmp/g1m-admin-sessions/abc.session; echo 1 >$T/tmp/g1m-admin-sessions/old.session
api POST "g1m_admin_sid=old" action=start | grep -q "Status: 401"
api POST "g1m_admin_sid=../abc" action=start | grep -q "Status: 401"
api POST "x=1; g1m_admin_sid=abc" "action=junk" | grep -q "Status: 400"
api POST "g1m_admin_sid=abc" "action=startup&value=no" | grep -q "Status: 400"
api POST "x=1; g1m_admin_sid=abc" "action=start" | grep -q '"accepted":"start"'; sleep 7; is MINING
;;
esac
for s in "$($P status)"; do printf '%s' "$s" | python3 -c 'import json,sys; json.load(sys.stdin)'; done
echo "PASS g1power $1"
