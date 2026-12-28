"""Offline only. Create a new non-release SquashFS. Never flash this output.

Usage: python3 collector_rootfs.py [--separate-tach|--cooling-only] NEW_FILE BETA1_SQUASHFS EF91483_SRC ARM_COLLECTOR
Use the src directory from ef91483319ae11123f94f4942ff22b46f3bd18bb and
the ARM binary from debug_roll_check.py. Requires Linux squashfs-tools,
qemu-arm and the three tests in the adjacent scripts directory. The beta
init launches Lua except in --cooling-only mode, which requires ARM_CC,
inhibits miner init and disables the legacy PWM and bridge helpers. No physical boot qualification.
That mode only requests maximum duty. No feedback or thermal admission. The diagnostic collector is dormant.
Timestamps are normalized and inherited internal release labels remain.
"""
import os
import stat
import subprocess as sp
import sys
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory

import collector_overlay as overlay
from collector_overlay import require

HERE = Path(__file__).resolve().parent
BASE = HERE.parents[1]
SOURCE = BASE.parent / "g1-onboard-gaps-7627046/src"
IMAGE = BASE / "releases/1.2.2-beta.1/G1M-1.2.2-beta.1-rootfs.squashfs"
LIMIT = 0xbf0000
UPDATES = {
    "usr/bin/custom-grin-miner.lua": ("miner/custom-grin-miner.lua", 0o755,
        "d4375f211e29bff45635dfefd1fc407c5b26919d35b3ce58daf2939fcd5dcdb4"),
    "www/cgi-bin/custom-miner-status": ("openwrt/cgi/custom-miner-status", 0o755,
        "3b13095d1d0d781f1a7e221869bd306dac8b7a60f65a0d9fc4e3246684a010f1"),
    "www/index.html": ("web/index.html", 0o644,
        "5cc92879ddc974c613458fe3f8268a6b695797539a01f6c4dc5e28a9e2eb08d4"),
}


def inventory(root):
    result = {}
    for path in root.rglob("*"):
        name = str(path.relative_to(root))
        st = path.lstat()
        if stat.S_ISREG(st.st_mode):
            value = sha256(path.read_bytes()).hexdigest()
        elif stat.S_ISLNK(st.st_mode):
            value = os.readlink(path)
        else:
            require(stat.S_ISDIR(st.st_mode), "special file")
            value = None
        result[name] = st.st_mode, st.st_nlink, value
    return result


def extract(image, root):
    sp.run(["unsquashfs", "-strict-errors", "-no-progress", "-d", root, image],
           stdout=sp.DEVNULL, check=True)


def build(destination, tmp):
    require(sha256(IMAGE.read_bytes()).hexdigest() ==
            "d2f906cddfc51267ccf39b416044be427b7b4f8011bf36881ab15fc786f7fdd1", "base image")
    root, final, packed = tmp/"stage", tmp/"verify", tmp/"candidate.squashfs"
    extract(IMAGE, root)
    before = inventory(root)
    for path in ["usr/bin/custom-pwmctl", "usr/bin/custom-fantach", "usr/bin/g1-railmon",
                 "usr/lib/lua/nixio.so", "usr/bin/lua", "usr/bin/custom-miner-status"]:
        require(path in before and stat.S_ISREG(before[path][0]), path)
    require(before["etc/rc.d/S99custom-miner"][2] == "../init.d/custom-miner", "init link")
    changes = overlay.files(root/overlay.INIT, collector.read_bytes())
    for path, (source, mode, digest) in UPDATES.items():
        data = (SOURCE/source).read_bytes().replace(b"\r\n", b"\n")
        require(sha256(data).hexdigest() == digest, source)
        changes[path] = data
    extra = set()
    if separate_tach:
        import tach_service
        extra = tach_service.stage(root, changes)
    added = {overlay.ROLL}
    if cooling:
        import cooling_image
        extra |= cooling_image.stage(root, changes)
        import commission_status
        commission_status.stage(changes)
        added.update((cooling_image.OWNER, cooling_image.SERVICE))
    nonexec = cooling_image.BRIDGE if cooling else ()
    for path, data in changes.items():
        target = root/path
        require(target.resolve() == target, path)
        if path in added:
            require(path not in before, path)
        else:
            require(stat.S_ISREG(before[path][0]) and before[path][1] == 1, path)
        with target.open("xb" if path in added else "wb") as stream:
            stream.write(data)
        target.chmod(0o644 if path in nonexec else UPDATES[path][1] if path in UPDATES else 0o755)
    expected = inventory(root)
    delta = {k for k in before.keys() | expected.keys() if before.get(k) != expected.get(k)}
    require(delta == set(changes) | extra, "unexpected staging delta "+str(delta ^ set(changes) ^ extra))
    overlay.check(root, {k:v for k,v in changes.items() if k not in UPDATES}, nonexec)
    sp.run(["mksquashfs", root, packed, "-noappend", "-comp", "xz", "-b", "262144",
            "-all-root", "-processors", "2", "-no-progress", "-all-time", "0", "-mkfs-time", "0"],
           check=True, stdout=sp.DEVNULL)
    size = packed.stat().st_size
    require(size <= LIMIT, "partition overflow")
    extract(packed, final)
    require(inventory(final) == expected, "round trip mismatch")
    overlay.check(final, {k:v for k,v in changes.items() if k not in UPDATES}, nonexec)
    sp.run(["sh", "-n", final/"www/cgi-bin/custom-miner-status"], check=True)
    sp.run(["qemu-arm", "-L", final, final/"usr/bin/lua", "-e",
            "assert(loadfile('usr/bin/custom-grin-miner.lua'))"], cwd=final, check=True)
    fixture = tmp/"src/miner"
    fixture.mkdir(parents=True)
    (fixture/"custom-grin-miner.lua").symlink_to(final/"usr/bin/custom-grin-miner.lua")
    for case in ("fan-loss", "pool-fifo", "result-history"):
        sp.run(["qemu-arm", "-L", final, final/"usr/bin/lua",
                SOURCE.parent/"scripts"/f"test-{case}.lua"], cwd=tmp, check=True, timeout=30)
    if separate_tach:
        tach_service.check_reader(final, tmp)
    raw = packed.read_bytes()
    with destination.open("xb") as stream:
        stream.write(raw)
    print(len(expected), "paths,", len(delta), "changes,", size, "bytes,", LIMIT-size, "spare")
    print(sha256(raw).hexdigest())


if __name__ == "__main__":
    cooling = sys.argv[1:2] == ["--cooling-only"]
    separate_tach = cooling or sys.argv[1:2] == ["--separate-tach"]
    if separate_tach:
        del sys.argv[1]
    if len(sys.argv) == 5:
        IMAGE, SOURCE, collector = (Path(x).resolve(strict=True) for x in sys.argv[2:])
    elif len(sys.argv) == 2:
        collector = BASE/"g1-debug-roll-4ebc699-v1.arm"
    else:
        raise SystemExit(__doc__)
    with TemporaryDirectory() as folder:
        build(Path(sys.argv[1]), Path(folder))
