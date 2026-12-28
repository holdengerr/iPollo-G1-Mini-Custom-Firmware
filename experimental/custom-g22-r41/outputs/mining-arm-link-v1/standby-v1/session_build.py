"""Offline ELF identity check. Optional temporary host packaging check. No approval or device transport."""
import json
from pathlib import Path
import shutil
import sys
from tempfile import TemporaryDirectory

source = Path(__file__).resolve().parents[1] / "campaign-g22-app-v1"
sys.path.insert(0, str(source))
import build as g22


def stage_candidate(body):
    # Use the original launch window for both checks. run_fresh
    # includes launch_permit and does not renew the ADC sample.
    before="if (!launch_permit(s) || !status_before_run(s)) return false;"
    after="if (!run_fresh(s,&window)) return false;\n    write32(RUN, 1u);"
    assert body.count(before)==body.count(after)==1
    assert body.index(before)<body.index("write32(RESULT_SLOT",body.index(before))<body.index(after)
    return body.replace(before,before.replace("launch_permit(s)","run_fresh(s,&window)"))


def provisioned(mcu):
    """Private copy only. The loader checks exactly one data word."""
    def replace(name, old, new):
        path=mcu/name
        raw=path.read_bytes()
        assert raw.count(old.encode())==1
        path.write_bytes(raw.replace(old.encode(),new.encode()))
    # Stash at the start of NOLOAD state until sense_begin. engine_init
    # later clears all runtime state, so use the latched sense identity then.
    replace("seam.S","_start:", """_start:
    csrci mstatus, 8
    la t0, 1f
    csrw mtvec, t0
    csrr t1, mtvec
    bne t0, t1, 1f""")
    replace("seam.S","    j boot_entry","""    li t0, 0x3000
    lw t1, 0(t0)
    srli t2, t1, 24
    li t0, 0xa5
    bne t0, t2, loader_reject
    slli t2, t1, 8
    beqz t2, loader_reject
    li t0, 0x4300
    sw t1, 0(t0)
    fence iorw, iorw
    lw t2, 0(t0)
    bne t1, t2, loader_reject
    j boot_entry""")
    replace("async_runtime.c","#define GL_SESSION 8421221u",
            "#define GL_SESSION (*(volatile const uint32_t *)(uintptr_t)0x3000u)")
    replace("campaign_engine.h",'_Static_assert(GL_SESSION > 0 && GL_SESSION <= UINT32_MAX, "session pin");',
            "/* Runtime tag checked before boot_entry. */")
    replace("sense.inc","    p->session=GL_SESSION;","""    uint32_t id=*(volatile const uint32_t *)(uintptr_t)0x4300u;
    if (id!=GL_SESSION || (id>>24)!=0xa5 || !(id&0xffffffu)) return;
    p->session=id;""")
    replace("sense.inc","if (p->session!=GL_SESSION || (prev","if (!p->session || p->session!=GL_SESSION || (prev")
    for tail in ("!(pending", "n>="):
        replace("sense.inc","if (p->session!=GL_SESSION || "+tail,
                "if (!p->session || p->session!=GL_SESSION || "+tail)
    replace("foreground.inc","    if (!gl_mcu_init(&s->engine.link, GL_SESSION, RETRY_TURNS))",
            """    uint32_t id=g1_sense_ram.session;
    if (!id || id!=GL_SESSION || !gl_mcu_init(&s->engine.link, id, RETRY_TURNS))""")


def inspect(session, check_pair=False, *, adc_review=None):
    if adc_review is not None and (session is not None or check_pair or adc_review not in ("base","candidate")):
        raise ValueError("ADC comparison is limited to the offline restart application")
    if not __debug__ or (session is not None and not 0 < session <= 0xffffffff):
        raise ValueError("requires assertions and a nonzero uint32")
    with TemporaryDirectory() as tmp:
        work = Path(tmp)
        root = work / "inputs"
        for name in ("protocol", "mcu"):
            shutil.copytree(source / name, root / name)
        shutil.copyfile(source / "external.json", root / "external.json")
        if session is None:
            provisioned(root / "mcu")
        else:
            path = root / "mcu/async_runtime.c"
            raw = path.read_bytes()
            old = b"#define GL_SESSION 8421221u"
            assert raw.count(old) == 1
            marker = (f"#define GL_SESSION {session}u\n"
                      "#define G1_LITERAL(x) #x\n#define G1_EXPAND(x) G1_LITERAL(x)\n"
                      '__asm__(".globl g1_session_id\\n.set g1_session_id, " G1_EXPAND(GL_SESSION));')
            path.write_bytes(raw.replace(old, marker.encode()))
        original = g22.ROOT
        original_sources = g22.external_sources
        def guarded_sources(folder):
            from hashlib import sha256
            original_sources(folder)
            if adc_review=="candidate":
                from adc_boundary import candidate, terminal_sequence
                changed=folder/"adc_candidate"
                changed.mkdir()
                candidate(changed)
                sense=root/"mcu/sense.inc"
                sense.write_text(terminal_sequence(sense))
                runtime=root/"mcu/async_runtime.c"
                runtime.write_text(stage_candidate(runtime.read_text()))
                for name,dest in (("bootstrap.c",root/"mcu"),("calibration.c",folder/"bootstrap")):
                    shutil.copyfile(changed/name,dest/name)
            guard=source.parent/"commission-early-clock-v1/early.py"
            raw=guard.read_bytes()
            assert sha256(raw).hexdigest()=="a987e7a8e80d3aeac1cf8348fe7702d10d998427aeedb5982290d9ad2a9cc646"
            namespace={}
            exec(compile(raw,str(guard),"exec"),namespace)
            namespace["reject_unbound"](folder/"adapters/boot_main.c",root/"mcu/clock_unbound.c")
            boot=folder/"adapters/boot_main.c"
            src=boot.read_text()
            assert src.count("    init_timer0();")==1 and src.count("static void init_timer0(")==1
            gate=Path(__file__).with_name("timer_progress.inc").read_text()
            src=src.replace("static void init_timer0(",gate+"\nstatic void init_timer0(")
            boot.write_text(src.replace("    init_timer0();",'''    init_timer0();
    if (!timer_progress(0x4000000u)) {
        __asm__ volatile("csrci mstatus, 8" ::: "memory");
        return;
    }'''))
        previous_stack = g22.stack
        if session is None:
            import importlib.util
            audit=(source/"stack.py").read_text()
            for addr in (0x1003c,0x10040,0x10044,0x10048,0x10054):
                audit=audit.replace(hex(addr), hex(addr+76))
            audit=audit.replace("sp,sp,-640 # 6dc0 ", "sp,sp,-716 # 6dc0 ")
            audit=audit.replace("ra,101d8 <full_boot_main>", "ra,102bc <full_boot_main>")
            (root/"shift.py").write_text(audit)
            spec=importlib.util.spec_from_file_location("shift",root/"shift.py")
            g22.stack=importlib.util.module_from_spec(spec)
            spec.loader.exec_module(g22.stack)
        try:
            g22.ROOT = root
            if session is None:
                g22.external_sources=guarded_sources
            result = g22.audit(work)
        finally:
            g22.external_sources=original_sources
            g22.ROOT = original
            g22.stack = previous_stack
        symbols = g22.command(work, g22.compiler("nm"), "-n", "app.elf")
        if session is None:
            assert "g1_session_id" not in symbols
            import struct, subprocess
            code=(work/"app.code").read_bytes()
            # Mask, direct vector to 0x10084, exact readback or self-loop.
            assert struct.unpack_from("<6I",code)==(0x30047073,0x297,0x08028293,
                                                     0x30529073,0x30502373,0x06629863)
            assert struct.unpack_from("<I",code,0x84)==(0x6f,)
            # Application entry only. Loader setup precedes these checks.
            def words(offset,*expected):
                assert struct.unpack_from(f"<{len(expected)}I",code,offset)==expected
            words(0x54,0x0062a023,0x0ff0000f,0x0002a383,0x00731463,0x0240006f)
            # The entry readback covers the park vector only. boot_entry
            # replaces it with boot_trap (0x100a8) without a CSR readback.
            words(0x94,0x00000297,0x01428293,0x30529073,0x21c000ef,0x0000006f)
            # mcause sign and pending bit 0, not an exact interrupt ID.
            words(0x124,0x342022f3,0x0e02d263,0x4f0002b7,0x05428293,
                  0x0002a303,0x00137313,0x0c030863)
            # Acknowledge then increment RAM 0x3de4. No host publication.
            words(0x154,0x4f0002b7,0x06028293,0x00100313,0x0062a023,
                  0x000042b7,0xde428293,0x0002a303,0x00130313,0x0062a023)
            # Both error branches above lead to one shared diagnostic.
            words(0x20c,0x4f0002b7,0x20828293,0x46440337,0xf0130313,
                  0x0062a023,0x0000006f)
            words(0x458,0x08000793,0x30479073)  # assign mie before enabling
            # ADC-only links move the provider. Verify the precise call
            # target via its ELF symbol and still require the false leaf.
            clock=0x3674
            if adc_review=="candidate":
                leaf,=[line.split() for line in symbols.splitlines()
                       if line.endswith(" tc_provider_available")]
                clock=int(leaf[0],16)-0x10000
                assert clock==0x368c, hex(clock)
            displacement=clock-0x2d0-0x3000
            assert clock%4==0 and 0<=displacement<2048
            words(0x2bc,0xfc010113,0x02112e23,0x02812c23,0x02912a23,
                  0x03212823,0x00003097,(displacement<<20)|0x80e7,0x18050e63)
            words(clock,0x00000513,0x00008067)
            # A future bound provider must also see two timer increments.
            # Failure masks interrupts and falls into the same return path.
            words(0x460,0x30046073,0x00000097,0xdc0080e7,0x02051063,0x30047073)
            words(0x474,0x03c12083,0x03812403,0x03412483,0x03012903,0x04010113,0x00008067)
            if adc_review is not None:
                return dict(result,session="data-word",deployable=False,profile=adc_review)
            from receipt_loader import linked
            code+=linked(work,code)
            cmd=["control_check.py","--restart"]
            if sys.argv[1]=="--object":
                cmd=["runtime_build.py","--restart",sys.argv[2]]
            subprocess.run(["wsl.exe","--exec","python3","-B",*cmd],
                           cwd=Path(__file__).resolve().parent,input=code,check=True)
            return dict(result, session="data-word", deployable=False)
        (entry,) = [line.split() for line in symbols.splitlines() if line.endswith(" g1_session_id")]
        assert entry[1] == "A" and int(entry[0], 16) == session
        if check_pair:
            import subprocess
            from hashlib import sha256
            code = (work / "app.code").read_bytes()
            assert session == 8421222 and sha256(code).hexdigest() == result["app_code_sha256"]
            subprocess.run(["wsl.exe", "--exec", "python3", "-B", "control_check.py", "--project"],
                           cwd=Path(__file__).resolve().parent, input=code, check=True)
        return dict(result, session=session, deployable=False)


if __name__ == "__main__":
    import os
    os.environ.setdefault("G22_BOOT_ADAPTERS", str(source.parent / "perf-engine/build"))
    os.environ.setdefault("G1M_CUSTOM_FIRMWARE_ROOT", str(source.parents[2] / "g1m-custom-firmware"))
    if sys.argv[1:]==["--adc-only"]:
        base=inspect(None,adc_review="base")
        print(base,flush=True)
        trial=inspect(None,adc_review="candidate")
        print(trial,flush=True)
        assert trial["app_code_sha256"]!=base["app_code_sha256"]
        print("linked ADC delta",trial["app_bytes"]-base["app_bytes"])
        sys.exit(0)
    if sys.argv[1:]==["--restart"] or (len(sys.argv)==3 and sys.argv[1]=="--object"):
        print(inspect(None))
        sys.exit(0)
    baseline = inspect(8421221)
    assert baseline["app_code_sha256"] == "babc51002643c4d2d9c77dbb050f0d73d0ffb946548ab75c93f23b9bd02ba722"
    trial = inspect(8421222, sys.argv[1:] == ["--project"])
    assert trial["app_code_sha256"] != baseline["app_code_sha256"]
    print(json.dumps([baseline, trial], indent=2))
