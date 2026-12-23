"""Check the real init entry points with inert bodies. Optional ARM sysroot."""
import fcntl
import pathlib
import shlex
import signal
import subprocess
import sys
import tempfile

Path = pathlib.Path
source = (Path(__file__).resolve().parents[1] / "src/openwrt/init/custom-miner.init").read_text()
signal.alarm(15)
shell, lock = ["sh"], "flock"
if len(sys.argv) == 2:
    root = Path(sys.argv[1]).resolve()
    arm = ["qemu-arm", "-L", str(root), str(root / "bin/busybox")]
    shell, lock = arm + ["ash"], shlex.join(arm + ["flock"])

with tempfile.TemporaryDirectory() as work:
    script = Path(work) / "service"
    path = Path(work) / "ownership"
    # Refuse to exercise any service body on the test host.
    assert source.count("/usr/bin/flock -n 9") == 1
    assert source.count("/var/run/custom-miner.start.lock") == 1
    # Exclude hardware functions entirely, even if their names change.
    assert all("9>&-" in line for line in source.splitlines()
               if "start-stop-daemon" in line and " -S " in line)
    delayed = source.split('sleep "$(cfg rail_telemetry_start_delay_seconds')[0]
    assert delayed.rstrip().endswith("exec 9>&-")
    entry = source[source.index("with_start_lock() {"):source.index("miner_start() {")]
    entry += source[source.index("miner_restart() {"):]
    script.write_text(entry.replace("/usr/bin/flock", lock).replace(
        "/var/run/custom-miner.start.lock", "ownership") + """
stop() { echo stop; }
miner_start() {
    echo start
    case "$mode" in
        wait) read -r done ;;
        fail) return 17 ;;
        child) (exec 9>&-; sleep 3; :) >/dev/null 2>&1 & echo "$!" ;;
    esac
}
mode=$2
case "$1" in start) start ;; restart) restart ;; stop) stop ;; esac
""")
    def run(action, mode="", code=0, lines=()):
        result = subprocess.run([*shell, script, action, mode], cwd=work,
                                timeout=2, capture_output=True, text=True)
        assert result.returncode == code, result
        assert result.stdout.splitlines() == list(lines), result

    with path.open("a") as owner:
        fcntl.flock(owner, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run("start", code=1)
        run("restart", code=1)
        run("stop", lines=["stop"])
    run("start", "fail", 17, ["start"])
    run("restart", lines=["stop", "start"])
    with subprocess.Popen([*shell, script, "restart", "wait"], cwd=work,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as first:
        try:
            assert first.stdout.readline() == "stop\n"
            assert first.stdout.readline() == "start\n"
            run("restart", code=1)
            run("start", code=1)
        finally:
            first.communicate("done\n", timeout=2)
        assert first.returncode == 0
    child = subprocess.check_output([*shell, script, "start", "child"],
                                    cwd=work, timeout=2, text=True).splitlines()
    assert child[0] == "start" and Path("/proc", child[1]).exists()
    run("start", lines=["start"])
    print("service ownership, restart exclusion, explicit stop and release passed")
