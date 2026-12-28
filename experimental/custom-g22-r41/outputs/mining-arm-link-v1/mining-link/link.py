"""Link with the original staged Linux provider and mining runtime, without deploying."""
from pathlib import Path
import subprocess as sp
import sys
from tempfile import TemporaryDirectory

here = Path(__file__).resolve().parent
base = here.parent / "standby-v1"
sys.path.insert(0, str(base))
import runtime_build as rt
from review_pin import emit

if not __debug__ or len(sys.argv) not in (2,4):
    raise SystemExit("python3 -B mining-link/link.py NEW_OBJECT [NEW_ENGINE PAIR.review]")
with TemporaryDirectory() as temp:
    work = Path(temp)
    def stage_review(root):
        emit(root,Path(sys.argv[3]))
        # Apply only after the frozen thermal and reactor sources were pinned.
        sp.run(["patch","--batch","--fuzz=0","-p1","-i",here/"foreground-clock.patch"],
               cwd=root,check=True)
    pin=stage_review if len(sys.argv)==4 else None
    inc, core, uart = rt.build_core(work, rt.arm, pool_patch=here/"accepted.patch",review_pin=pin)
    # Apply only to the hash-verified private build input. Preserve the
    # original explicit-argument-only source for older SD packages.
    tach = here.parent/"campaign-live-tach-v1"/"tach.c"
    patched = work/"native_tach.c"
    sp.run(["patch","--batch","--fuzz=0","-o",patched,tach,here/"tach-default.patch"],check=True)
    core[core.index(tach)] = patched
    image = work / "mining.o"
    sp.run([rt.arm, *inc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2", "-pthread",
            "-r", here/"mining_link.c",here/"receipts.c","control.c", "linux_io.c", "linked.c", "debug_child.c",
            "device.c", "activation_loop.c", uart, base.parent/"campaign-pool-adapter-v1/pool_connect.c",
            *core, "-o", image], cwd=base, check=True)
    nm = rt.arm.with_name(rt.arm.name[:-3]+"nm")
    symbols = sp.check_output([nm, "--defined-only", image], text=True)
    names = {line.split()[-1] for line in symbols.splitlines() if line.split()}
    required = set("mining_arm mining_prepare mining_child linked_worker_arm linux_io_bind gu_open gu_attach device_step runtime_login runtime_work gp_reply pl_commit".split())
    assert required <= names, required - names
    assert not names.intersection({"main", "test_attach", "test_work", "__wrap_g1_pool_open"})
    with Path(sys.argv[1]).open("xb") as out:
        out.write(image.read_bytes())
    if len(sys.argv)==4:
        exe=work/"g1-engine"
        sp.run([rt.arm,*inc,"-std=c11","-O2","-Wall","-Wextra","-Werror","-static","-pthread",
                "-s",here/"engine.c",here/"board.c",image,"-o",exe],cwd=base,check=True)
        if exe.stat().st_size>1024*1024: raise ValueError("host exceeds reviewed bundle bound")
        with Path(sys.argv[2]).open("xb") as out:
            out.write(exe.read_bytes())
        Path(sys.argv[2]).chmod(0o755)
    print("ARM mining object", image.stat().st_size)
