"""Check the miner's open mode on a disposable Linux PTY.

Run python3 tests/uart-cloexec.py lua5.1 on an equivalent libc, or supply
qemu-arm -L SYSROOT SYSROOT/usr/bin/lua as the interpreter command.
Requires procfs. The miner is compiled but never started.
"""
import os
from pathlib import Path
import pty
import re
import select
import subprocess
import sys
import tempfile
import tty

source = Path(__file__).resolve().parents[1] / "src/miner/custom-grin-miner.lua"
modes = re.findall(r'^[ \t]*local serial = io\.open\(tty, "([^"]+)"\)$',
                   source.read_text(), re.MULTILINE)
if not __debug__ or len(sys.argv) < 2 or modes != ["r+be"]:
    raise SystemExit("Expected an interpreter command and a single close-on-exec UART open")

fixture = r"""
local path, mode, expected, miner = ...
assert(loadfile(miner))
assert(path:match("^/dev/pts/%d+$"))
local stream = assert(io.open(path, mode))
local probe = [[
test -d /proc/$$/fd || exit 2
for fd in /proc/$$/fd/[0-9]*; do
  if test "$fd" -ef "]] .. path .. [["; then
    echo present
    exit 0
  fi
done
echo absent
exit 1
]]
local p = assert(io.popen(probe))
assert(p:read("*l") == expected)
p:close()
local rc = os.execute("(" .. probe .. ") >/dev/null")
assert(rc == (expected == "present" and 0 or 256))
assert(stream:write("still-open"))
assert(stream:flush())
assert(stream:read(2) == "ok")
assert(stream:close())
"""

def exercise(script, mode, expected):
    master, slave = pty.openpty()
    try:
        tty.setraw(slave)
        cmd = [*sys.argv[1:], script, os.ttyname(slave), mode, expected, source]
        with subprocess.Popen(cmd, stdin=subprocess.DEVNULL) as child:
            try:
                data = b""
                while len(data) < 10:
                    assert select.select([master], [], [], 5)[0], "short parent write"
                    chunk = os.read(master, 10 - len(data))
                    assert chunk
                    data += chunk
                assert data == b"still-open"
                assert os.write(master, b"ok") == 2
                assert child.wait(timeout=5) == 0
            finally:
                if child.poll() is None:
                    child.kill()
    finally:
        os.close(slave)
        os.close(master)
    print(mode, expected, "in both shells, parent read/write OK")


with tempfile.TemporaryDirectory() as tmp:
    script = Path(tmp) / "check.lua"
    script.write_text(fixture)
    exercise(script, "r+b", "present")
    exercise(script, modes[0], "absent")
