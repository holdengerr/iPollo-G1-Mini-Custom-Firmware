"""Offline PTY only. Run in WSL using the extracted ARM interpreter."""
import os,pty,tty,termios,subprocess as sp,sys
from pathlib import Path
from tempfile import TemporaryDirectory
if not __debug__ or len(sys.argv)!=2:
    raise SystemExit("python3 scripts/test-serial-update.py /path/to/extracted-arm-root")
r=Path(sys.argv[1]).resolve()
source=Path("src/miner/custom-grin-miner.lua").read_text()
start=source.index('local serial = io.open(tty, "r+be")')
setup=source[start:source.index("drain_serial(serial, 2000)",start)]
assert 'assert(serial:setvbuf("no"))' in setup
lua="""
local tty = arg[1]
local s
if arg[2]=="candidate" then
""" + setup + """
  s = serial
else
  s = assert(io.open(tty, arg[2]=="exec" and "r+be" or "r+b"))
  if arg[2]=="unbuffered" then assert(s:setvbuf("no")) end
end
-- Check both launch paths against the actual stream before consuming data.
assert(tty:match("^/dev/pts/%d+$"))
local probe=[[
test -d /proc/$$/fd && command -v readlink >/dev/null || exit 2
for fd in /proc/$$/fd/[0-9]*; do
  if [ "$(readlink "$fd")" = "]]..tty..[[" ]; then echo present; exit 0; fi
done
echo absent
exit 37
]]
local child=assert(io.popen(probe))
local inherited=child:read("*l")
child:close()
local status=os.execute("( "..probe.." ) >/dev/null")
if arg[2]=="candidate" or arg[2]=="exec" then
  assert(inherited=="absent" and status==37*256)
else
  assert(inherited=="present" and status==0)
end
local a=assert(s:read(256))
if arg[3]=="reply" then assert(s:write("REPLY")); assert(s:flush()) end
local b=s:read(256) or ""
io.stdout:write(a..b)
s:close()
"""
with TemporaryDirectory() as d:
 p=Path(d)/"probe.lua"
 p.write_text(lua)
 for mode,action in [('default','read'),('default','reply'),('exec','reply'),('unbuffered','reply'),('candidate','reply')]:
  for total in (264,372,512):
    m,s=pty.openpty()
    try:
        tty.setraw(s)
        a=termios.tcgetattr(s)
        a[6][termios.VTIME]=1
        a[6][termios.VMIN]=0
        termios.tcsetattr(s,termios.TCSANOW,a)
        wire=bytes(i%251 for i in range(total))
        assert os.write(m,wire)==len(wire)
        received=sp.check_output(["qemu-arm",r/"lib/libc.so","--library-path",str(r/"lib")+":"+str(r/"usr/lib"),r/"usr/bin/lua",p,os.ttyname(s),mode,action],timeout=4)
        assert received==wire[:len(received)]
        os.set_blocking(m,False)
        if action=="reply": assert os.read(m,16)==b"REPLY"
        expected=256 if mode in ("default","exec") and action=="reply" else total
        assert len(received)==expected,(mode,action,total,len(received))
        print(total,mode,action,len(received),"missing",len(wire)-len(received))
    finally:
        os.close(s)
        os.close(m)
