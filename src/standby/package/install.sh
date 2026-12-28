#!/bin/sh
# Installs or removes the power package. Run on the miner from the unpacked package folder.
#   install.sh install | remove | check
# Adds five files. Changes no existing file, no G22 image and no regulator setting.
export LC_ALL=C
cd "$(dirname "$0")" || exit 1
F="usr/bin/g1ctl usr/bin/g1power etc/init.d/g1-power www/cgi-bin/g1-power"
check() { for f in $F; do cmp -s "root/$f" "/$f" || { echo "differs /$f"; return 1; }; done; echo "installed files match"; }
case "$1" in
install)
	grep -q '^G1M-1\.2\.1' /etc/g1m-version 2>/dev/null || grep -q 'G1M-1\.2\.1' /etc/g1m-version || { echo "HOLD version"; exit 1; }
	sha256sum -c SHA256SUMS >/dev/null || { echo "HOLD package damaged"; exit 1; }
	[ "$(df -k /overlay | awk 'END{print $4}')" -gt 1024 ] || { echo "HOLD space"; exit 1; }
	for p in /tmp/g1-power.pid /tmp/g1-power.busy; do [ -s $p ] && kill -0 "$(cat $p)" 2>/dev/null && { echo "HOLD standby or a power command is active"; exit 1; }; done
	[ -x /etc/init.d/g1-power ] && /etc/init.d/g1-power stop
	for f in $F; do cp "root/$f" "/$f.new" && chown 0:0 "/$f.new" && chmod 755 "/$f.new" && mv "/$f.new" "/$f" || { echo "HOLD copy $f"; exit 1; }; done
	[ -f /etc/g1power.conf ] || { cp root/etc/g1power.conf /etc/g1power.conf; chown 0:0 /etc/g1power.conf; chmod 644 /etc/g1power.conf; }
	sync; check || exit 1
	/etc/init.d/g1-power enable; /etc/init.d/g1-power start; echo "installed" ;;
remove)
	[ -s /tmp/g1-power.pid ] && kill -0 "$(cat /tmp/g1-power.pid)" 2>/dev/null && { echo "HOLD run g1power start first"; exit 1; }
	/etc/init.d/custom-miner enable
	/etc/init.d/g1-power stop; /etc/init.d/g1-power disable
	for f in $F etc/g1power.conf; do rm -f "/$f"; done; sync; echo "removed" ;;
check) check ;;
*) echo "usage: install.sh install|remove|check"; exit 2 ;;
esac
