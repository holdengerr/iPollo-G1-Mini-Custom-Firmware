#!/bin/sh

OUT_DIR=/tmp
BASENAME="g1m-support-$(date -u +%Y%m%dT%H%M%SZ)"
WORK_DIR="$OUT_DIR/$BASENAME"
ARCHIVE="$OUT_DIR/$BASENAME.tgz"

mkdir -p "$WORK_DIR" || exit 1

copy_if_present() {
	[ -f "$1" ] || return 0
	cp "$1" "$WORK_DIR/$2" 2>/dev/null || true
}

sanitize_json() {
	[ -f "$1" ] || return 0
	sed \
		-e 's/"password":"[^"]*"/"password":"[redacted]"/g' \
		-e 's/"configured_pool_user":"[^"]*"/"configured_pool_user":"[redacted]"/g' \
		-e 's/"user":"[^"]*"/"user":"[redacted]"/g' \
		"$1" > "$WORK_DIR/$2" 2>/dev/null || true
}

sanitize_log() {
	[ -f "$1" ] || return 0
	sed \
		-e 's/"login":"[^"]*"/"login":"[redacted]"/g' \
		-e 's/"pass":"[^"]*"/"pass":"[redacted]"/g' \
		-e 's/"password":"[^"]*"/"password":"[redacted]"/g' \
		-e 's/"configured_pool_user":"[^"]*"/"configured_pool_user":"[redacted]"/g' \
		-e 's/"user":"[^"]*"/"user":"[redacted]"/g' \
		"$1" > "$WORK_DIR/$2" 2>/dev/null || true
}

sanitize_config() {
	[ -f "$1" ] || return 0
	sed \
		-e "/pool_user/s/'[^']*'/'[redacted]'/" \
		-e "/pool_password/s/'[^']*'/'[redacted]'/" \
		"$1" > "$WORK_DIR/$2" 2>/dev/null || true
}

# Only source builds install this reporting entry point.
(
	set -C
	if [ -x /usr/bin/g1-fan-samples ]; then
		/usr/bin/g1-fan-samples 2>/dev/null || echo status=unavailable
	else
		echo status=missing
	fi > "$WORK_DIR/fan-samples.txt"
) || exit 1

sanitize_json /tmp/custom-miner-stats.json custom-miner-stats.json
sanitize_log /tmp/custom-miner.log custom-miner.log
copy_if_present /root/g1m-mcu-loader-last.log g1m-mcu-loader-last.log
copy_if_present /root/custom-miner-last-exit.json custom-miner-last-exit.json
copy_if_present /tmp/custom-stratum-nc.err custom-stratum-helper.err
copy_if_present /tmp/g1-rail-telemetry.json g1-rail-telemetry.json
copy_if_present /www/custom-miner-profile.json custom-miner-profile.json
copy_if_present /root/g1m-state.env g1m-state.env
copy_if_present /root/custom-miner-ddr-accounting.json custom-miner-ddr-accounting.json
sanitize_config /etc/config/g1m config-g1m
copy_if_present /etc/g1m-version g1m-version
copy_if_present /etc/g1m-release.json g1m-release.json
copy_if_present /tmp/g1m-history.jsonl g1m-history.jsonl
copy_if_present /tmp/g1-admin-control.log g1-admin-control.log
copy_if_present /tmp/g1-admin-restart.log g1-admin-restart.log
copy_if_present /tmp/g1-admin-profile.log g1-admin-profile.log
copy_if_present /tmp/g1-perf-setup.log g1-perf-setup.log

{
	echo "generated_at=$(date -u +%FT%TZ)"
	echo "local_date=$(date 2>/dev/null || true)"
	echo "uptime=$(uptime 2>/dev/null || true)"
	echo "cmdline=$(cat /proc/cmdline 2>/dev/null || true)"
	echo
	echo "processes:"
	ps w 2>/dev/null || true
	echo
	echo "filesystem:"
	df -h 2>/dev/null || true
	echo
	echo "mounts:"
	mount 2>/dev/null || cat /proc/mounts 2>/dev/null || true
	echo
	echo "loop devices:"
	losetup -a 2>/dev/null || true
	echo
	echo "mtd:"
	cat /proc/mtd 2>/dev/null || true
	echo
	echo "network addresses:"
	ip addr show 2>/dev/null || ifconfig -a 2>/dev/null || true
	echo
	echo "network routes:"
	ip route show 2>/dev/null || route -n 2>/dev/null || true
	echo
	echo "resolver:"
	cat /tmp/resolv.conf.auto 2>/dev/null || cat /etc/resolv.conf 2>/dev/null || true
	echo
	echo "i2c devices:"
	ls -l /dev/i2c-* 2>/dev/null || true
	echo
	echo "reset leds:"
	for led in /sys/class/leds/reset*; do
		[ -d "$led" ] || continue
		printf '%s brightness=' "$(basename "$led")"
		cat "$led/brightness" 2>/dev/null || echo unreadable
	done
	echo
	echo "mcu route gpio hints:"
	for gpio in 96 97 98; do
		printf 'gpio%s=' "$gpio"
		cat "/sys/class/gpio/gpio$gpio/value" 2>/dev/null || echo unavailable
	done
	echo
	echo "system log tail:"
	logread 2>/dev/null | tail -n 240 || true
	echo
	echo "kernel log tail:"
	dmesg 2>/dev/null | tail -n 160 || true
} > "$WORK_DIR/system.txt"

(
	cd "$WORK_DIR" || exit 1
	for file in *; do
		[ -f "$file" ] || continue
		sha256sum "$file" 2>/dev/null || true
	done
) > "$WORK_DIR/manifest-sha256.txt"

tar -czf "$ARCHIVE" -C "$OUT_DIR" "$BASENAME" >/dev/null 2>&1 || exit 1
echo "$ARCHIVE"
