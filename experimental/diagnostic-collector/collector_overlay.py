"""Build a separate offline rootfs overlay. Never apply to a running system.

Apply only to a disposable, fully assembled build tree after all release
install and sync steps. Use --check-root before packing and on a fresh
extraction. Does not authorize deployment or start a collector. Require
independently established ttyS1 mining route, vacant ttyS2, fresh private
log, retired cache and a supervised parent before selecting rolling mode.
"""
import argparse
from hashlib import sha256
from io import BytesIO
import json
from pathlib import Path
import stat
import subprocess
import tarfile

INIT = "etc/init.d/custom-miner"
CAP = "usr/bin/g1m-debug-capture"
READ = "usr/bin/g1m-debug-readback"
ROLL = "usr/bin/g1-debug-roll"
PINS = {
    "deff69799c8c334890c19064ee76537f9b6b117f49b07346e29d207428b1cc87",
    "e4597807295986dff8dd7a468cae1514312c69abb7a8430ae5d0f16285e93013",
}
ARM = "6fee40488ca6219d0092ce1ef3f81715ecfc92d60544f1632263f8aa7ea46915"


def require(ok, label):
    if not ok:
        raise ValueError(label)


def files(source, binary):
    init = source.read_bytes().replace(b"\r\n", b"\n")
    require(sha256(init).hexdigest() in PINS, "unreviewed init")
    require(sha256(binary).hexdigest() == ARM, "unreviewed ARM collector")
    start = init.index(b"start_debug_capture() {")
    end = init.index(b"preflight() {", start)
    init = init[:start] + init[end:]
    for line in (b"DEBUG_CAPTURE_PID_FILE=/var/run/g1m-debug-capture.pid\n",
                 b"\tstart_debug_capture\n", b"\tstop_debug_capture\n"):
        require(init.count(line) == 1, "unexpected init hooks")
        init = init.replace(line, b"")
    for token in (b"debug_capture", b"DEBUG_CAPTURE", b"g1m-debug-capture", b"ttyS2-debug-raw"):
        require(token not in init, "residual capture hook")
    for token in (b"g1-railmon", b"custom-fantach", b"MINER_SUPERVISOR"):
        require(token in init, "missing service reference")
    # Tombstone inherited executable paths, including sync-root copies.
    # Dashboard consumers invoke readback even when capture is disabled.
    read = b"""#!/bin/sh
printf '%s\\n' '{"ok":false,"source":"debug-uart","error":"supervised capture unavailable to legacy readback"}'
"""
    result = {INIT: init, CAP: b"#!/bin/sh\nexit 1\n", READ: read, ROLL: binary}
    for path in (INIT, CAP, READ):
        subprocess.run(["sh", "-n"], input=result[path], check=True)
    require(subprocess.run(["sh"], input=result[CAP]).returncode == 1, "capture stub")
    reply = subprocess.check_output(["sh"], input=read)
    require(json.loads(reply)["ok"] is False, "readback stub")
    return result


def check(root, expected, nonexec=()):
    for name, data in expected.items():
        path = root
        for part in name.split("/"):
            path = path / part
            require(not path.is_symlink(), "symlink " + name)
        st = path.stat()
        require(stat.S_ISREG(st.st_mode) and st.st_nlink == 1 and
                stat.S_IMODE(st.st_mode) == (0o644 if name in nonexec else 0o755) and path.read_bytes() == data, name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("init", type=Path)
    parser.add_argument("arm", type=Path)
    dest = parser.add_mutually_exclusive_group(required=True)
    dest.add_argument("--output", type=Path)
    dest.add_argument("--check-root", type=Path)
    args = parser.parse_args()
    expected = files(args.init, args.arm.read_bytes())
    if args.check_root:
        check(args.check_root, expected)
        print("Four staged paths verified")
        return
    buf = BytesIO()
    with tarfile.open(fileobj=buf, mode="w") as tar:
        for name, data in expected.items():
            entry = tarfile.TarInfo(name)
            entry.mode, entry.size = 0o755, len(data)
            tar.addfile(entry, BytesIO(data))
    with args.output.open("xb") as out:
        out.write(buf.getvalue())
    print(args.output, sha256(buf.getvalue()).hexdigest())


if __name__ == "__main__":
    main()
