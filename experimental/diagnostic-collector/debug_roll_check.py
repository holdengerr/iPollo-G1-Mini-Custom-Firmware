"""Local binary stream + clean shutdown check. No physical device access."""
import hashlib
import os
from pathlib import Path
import pty
import subprocess as sp
import sys
import tempfile
import termios
import time

HERE = Path(__file__).resolve().parent
ARM = os.environ.get("ARM_CC", "arm-linux-gnueabihf-gcc")
FLAGS = ["-std=c11","-Wall","-Wextra","-Werror","-O2"]
CAP = 262144


def wait(test, child):
    deadline = time.monotonic()+3
    while not test():
        assert child.poll() is None and time.monotonic()<deadline
        time.sleep(.01)


def trial(tmp, master, slave, mode=None):
    output = tmp/"ttyS2-debug-raw.bin"
    source = (HERE/"debug_roll.c").read_text()
    dev = os.fstat(slave).st_rdev
    for before, after in [
        ('"/dev/ttyS2"',f'"{os.ttyname(slave)}"'), ('"/tmp"',f'"{tmp}"'),
        ('major(st.st_rdev)!=4 || minor(st.st_rdev)!=66',
         f'major(st.st_rdev)!={os.major(dev)} || minor(st.st_rdev)!={os.minor(dev)}'),
        ('getuid()!=0 || geteuid()!=0', f'getuid()!={os.getuid()} || geteuid()!={os.getuid()}')]:
        assert source.count(before)==1
        source = source.replace(before,after)
    exe = tmp/"pty-roll"
    sp.run(["cc",*FLAGS,"-x","c","-","-o",exe],input=source.encode(),check=True)
    command = [exe,os.ttyname(slave),"/tmp/ttyS2-debug-raw.bin","3000000"]
    original = termios.tcgetattr(slave)
    if mode is not None:
        host=tmp/"controller"
        sp.run(["cc","-std=gnu11",*FLAGS[1:],HERE/"debug_child.c",
                HERE/"debug_child_check.c","-o",host],check=True)
        def run(which):
            sp.run([host,exe,"rolling",Path("/proc/sys/kernel/random/boot_id").read_text().strip(),
                    str(master),str(which)],pass_fds=(master,),cwd=tmp,stderr=sp.PIPE,timeout=5,check=True)
        run(mode)
        path=tmp/"rolling.log"
        log=path.read_bytes()
        assert path.stat().st_mode & 0o777 == 0o600
        assert b"debug start " in log and b"debug end " in log and b"debug bytes=" in log
        run(3)
        assert path.read_bytes()==log
        assert termios.tcgetattr(slave)==original
        return
    os.set_blocking(master,False)
    output.write_bytes(b"preserve")
    assert sp.run(command).returncode==1 and output.read_bytes()==b"preserve"
    output.unlink()
    with sp.Popen(command,stderr=sp.PIPE) as child:
        try:
            wait(lambda:termios.tcgetattr(slave)[3]==0,child)
            assert sp.run(command).returncode==1
            data = bytearray()
            for count in [317, CAP-317, 9, 2*CAP+123]:
                block = os.urandom(count)
                data.extend(block)
                view = memoryview(block)
                deadline=time.monotonic()+3
                while view:
                    assert child.poll() is None and time.monotonic()<deadline
                    try:
                        sent = os.write(master,view[:8192])
                    except BlockingIOError:
                        time.sleep(.001)
                        continue
                    assert sent>0
                    view = view[sent:]
                wait(lambda:output.exists() and output.read_bytes()==data[-CAP:],child)
            st = output.stat()
            time.sleep(1.1)
            assert st.st_ino==output.stat().st_ino and st.st_mtime_ns==output.stat().st_mtime_ns
            child.terminate()
            assert child.wait(timeout=2)==0
            log = child.stderr.read()
            assert f"debug bytes={len(data)} ".encode() in log
            print(log.decode().strip())
            assert termios.tcgetattr(slave)==original
            assert output.read_bytes()==data[-CAP:]
            print("PTY bytes",len(data),"retained",st.st_size,"idle unchanged, stopped cleanly")
        finally:
            if child.poll() is None:
                child.kill()
                child.wait()


if __name__=="__main__":
    if not __debug__:
        raise SystemExit("enable assertions")
    with tempfile.TemporaryDirectory() as root:
        tmp=Path(root)
        binary=tmp/"collector.arm"
        sp.run([ARM,*FLAGS,"-static","-s",HERE/"debug_roll.c","-o",binary],check=True)
        assert sp.run(["qemu-arm",binary]).returncode==2
        for mode in (0,1,2):
            with tempfile.TemporaryDirectory(dir=tmp) as work:
                master,slave=pty.openpty()
                try:
                    trial(Path(work),master,slave,mode)
                finally:
                    os.close(master)
                    os.close(slave)
        master,slave=pty.openpty()
        try:
            trial(tmp,master,slave)
        finally:
            os.close(master)
            os.close(slave)
        b=binary.read_bytes()
        print(len(b),hashlib.sha256(b).hexdigest())
        if len(sys.argv)==2:
            with Path(sys.argv[1]).open("xb") as stream:
                stream.write(b)
