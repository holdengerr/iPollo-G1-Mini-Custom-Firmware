"""Check the real init entry points with inert bodies. Optional ARM sysroot."""
import fcntl
import os
import time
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
    assert source.count("/var/run/custom-miner.start.lock") == 2
    # Exclude hardware functions entirely, even if their names change.
    assert all("9>&-" in line for line in source.splitlines()
               if "start-stop-daemon" in line and " -S " in line)
    delayed = source.split('sleep "$delay" && with_start_lock rail_if_current')[0]
    assert delayed.rstrip().endswith("exec 9>&-")
    entry = source[source.index("run_with_service_fd() {"):source.index("miner_start() {")]
    entry = entry[:entry.index("launch_rail() {")] + entry[entry.index("rail_if_current() {"):]
    entry += source[source.index("miner_restart() {"):]
    entry = entry.replace("/usr/bin/g1-railmon", "rail-tool")
    script.write_text(entry.replace("/usr/bin/flock", lock).replace(
        "/var/run/custom-miner.start.lock", "ownership") + """
PID_FILE=miner.pid
LOG_FILE=rail.log
launch_rail() { echo launched >> launches; }
cfg() {
    if [ "$1" = rail_telemetry_enabled ] && [ "$mode" != 0 ]; then echo 1; else echo "$mode"; fi
}
test_schedule() {
    generation="$(supervisor_generation)" || return 1
    schedule_rail "$generation"
}
stop() { echo stop; }
miner_start() {
    [ -z "$G1M_RECOVERY_FD" ] || return 21
    echo start
    case "$mode" in
        1) echo "$$" > miner.pid; schedule_rail "$(supervisor_generation)" "$1" "$recovery_delay" ;;
        wait) read -r done ;;
        fail|3) return 17 ;;
        child) (exec 9>&-; sleep 3; :) >/dev/null 2>&1 & echo "$!" ;;
    esac
}
action=$1
mode=$2
case "$1" in
    ready) recovery_ready ;;
    schedule) with_start_lock test_schedule; wait ;;
    check) with_start_lock rail_if_current "$mode" ;;
    start) start ;; restart) restart ;; stop) stop ;; esac
""")
    def run(action, mode="", code=0, lines=()):
        result = subprocess.run([*shell, script, action, mode], cwd=work,
                                timeout=2, capture_output=True, text=True)
        assert result.returncode == code, result
        assert result.stdout.splitlines() == list(lines), result

    def recovery(fd, mode="2", code=0, lines=("start",), action="start"):
        # Reproduce the launcher mapping without retaining a second descriptor.
        command = f'exec 9>&{fd} {fd}>&-; exec "$@"' if fd != 9 else 'exec "$@"'
        proc = subprocess.run(["sh", "-c", command, "map", *shell, script, action, mode],
                              env=dict(os.environ, G1M_RECOVERY_FD="9"), pass_fds=(fd,),
                              cwd=work, capture_output=True, text=True, timeout=3)
        assert proc.returncode == code and proc.stdout.splitlines() == list(lines), proc

    tool = Path(work) / "rail-tool"
    tool.touch(mode=0o700)
    run("ready", "0", code=1)
    run("ready", "1")
    run("ready", "901", code=1)
    live = Path(work) / "miner.pid"
    live.write_text(f"{os.getpid()}\n")
    run("ready", "1", code=1)
    live.unlink()
    with path.open("a") as owner:
        fcntl.flock(owner, fcntl.LOCK_EX | fcntl.LOCK_NB)
        run("start", code=1)
        run("restart", code=1)
        run("stop", lines=["stop"])
        with path.open("a") as other, (Path(work) / "wrong").open("a") as wrong:
            recovery(other.fileno(), code=1, lines=())
            recovery(wrong.fileno(), code=1, lines=())
        recovery(owner.fileno(), "fail", 1, ())
        recovery(owner.fileno(), "3", 2)
        run("restart", code=1)
        recovery(owner.fileno())

        recovery(owner.fileno(), "1")
        assert (Path(work) / "launches").read_text() == "launched\n"
        (Path(work) / "launches").unlink()
        run("start", code=1)
    with path.open("a") as unlocked:
        recovery(unlocked.fileno(), code=1, lines=(), action="restart")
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
    pidfile = Path(work) / "miner.pid"
    launches = Path(work) / "launches"
    with subprocess.Popen(["sleep", "8"]) as original:
        try:
            pidfile.write_text(f"{original.pid}\n")
            run("schedule", "0")
            assert launches.read_text() == "launched\n"
            run("check", f"{original.pid}:1", code=1)
            with subprocess.Popen([*shell, script, "schedule", "1"], cwd=work) as pending:
                for _ in range(100):
                    if (Path(work) / "rail.log").exists():
                        break
                    time.sleep(.01)
                else:
                    raise AssertionError("delayed launch never scheduled")
                pidfile.write_text(f"{os.getpid()}\n")
                assert pending.wait(timeout=3) == 0
            assert "skipped" in (Path(work) / "rail.log").read_text()
            assert launches.read_text() == "launched\n"
            run("schedule", "1")
            assert launches.read_text() == "launched\n" * 2
        finally:
            original.terminate()
    log = Path(work) / "rail.log"
    log.unlink()
    with subprocess.Popen([*shell, script, "schedule", "1"], cwd=work) as pending:
        for _ in range(100):
            if log.exists():
                break
            time.sleep(.01)
        else:
            raise AssertionError("delayed launch never scheduled")
        with path.open("a") as owner:
            fcntl.flock(owner, fcntl.LOCK_EX)
            assert pending.wait(timeout=3) == 0
            assert "ownership unavailable" in log.read_text()
    assert launches.read_text() == "launched\n" * 2
    run("schedule", "00")
    assert launches.read_text() == "launched\n" * 3
    pidfile.unlink()
    run("check", "2:1", code=1)
    print("zero delay, missing and replaced PID, changed birth, lock conflict and valid delay passed")

# A replacement in the same supervisor must never overwrite first identity.
with tempfile.TemporaryDirectory() as work:
    supervisor = Path(__file__).resolve().parents[1] / "src/openwrt/bin/g1m-miner-supervisor"
    fixture = Path(work) / "supervisor"
    fixture.write_text(supervisor.read_text().replace("/var/run/g1m-first-reader", "first")
                       .replace("/root/custom-miner-last-exit.json", "state")
                       .replace("MIN_DELAY=5", "MIN_DELAY=0"))
    proc = subprocess.Popen([*shell, str(fixture), "sh", "-c",
                             "echo $$ >> children; exec sleep 0.3"], cwd=work)
    try:
        children = Path(work) / "children"
        for _ in range(200):
            if children.exists() and len(children.read_text().splitlines()) >= 2:
                break
            time.sleep(.01)
        ids = children.read_text().splitlines()
        assert len(ids) >= 2 and ids[0] != ids[1]
        sup, first = (Path(work) / "first").read_text().split()
        assert sup == f"{proc.pid}:{Path(f'/proc/{proc.pid}/stat').read_text().split()[21]}"
        assert first.split(":")[0] == ids[0] and int(first.split(":")[1]) > 0
    finally:
        proc.terminate()
        proc.wait(timeout=2)
