"""Build device runtime objects without any test entry or simulated inputs."""
from pathlib import Path
import subprocess as sp
import tempfile
import sys
from loader_parts import emit

here=Path(__file__).resolve().parent
arm=here.parents[2]/"tools/arm-gnu/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-linux-gnueabihf/bin/arm-none-linux-gnueabihf-gcc"

def build_core(root,compiler,restart=None,*,pool_patch=None,review_pin=None):
    from hashlib import sha256
    pool=here.parent/"campaign-pool-adapter-v1"
    for name,digest in (("pool_connect.c","3dae002a1f76fcca6c9a2de260ead4f07b2bee515798e7f0735af82c1d8a00e9"),
                        ("pool_connect.h","f36c97303de395332d1fde4b77b33e8d7bcb2bccac43e4071080cd5bb41a9ae0")):
        assert sha256((pool/name).read_bytes()).hexdigest()==digest
    from shutil import copytree
    import importlib.util
    split=here.parent/"campaign-rail-split-v1"
    for name,digest in (("split.py","f28ab2a9dd45cfea0ee713850c23c14ba5b2abf3aa33d8e78aec23fd56a4bcc8"),
                        ("rail_split.c","71ffe88a411d1c890b61cb334acf2125dc5467eb765218404147f7acd6bcfc02"),
                        ("rail_split.h","02cedf624a20b2c46f8cebfd00e1736646ab6fc03c715a2d99dc68f10e7ec07e")):
        assert sha256((split/name).read_bytes()).hexdigest()==digest
    host=root/"host"
    copytree(here.parent/"campaign-gate-window-v1/host",host)
    spec=importlib.util.spec_from_file_location("split",split/"split.py")
    overlay=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(overlay)
    overlay.apply(host)
    if pool_patch is not None:
        sp.run(["patch","--batch","--fuzz=0","-p1","-i",pool_patch],cwd=host/"src",check=True)
        if review_pin is not None:
            sp.run(["patch","--batch","--fuzz=0","-p1","-i",pool_patch.with_name("rollover.patch")],cwd=host,check=True)
    # Extend only the staged copy, preserving the original ledger format and writer.
    for name,digest in (("proof_ledger.c","169e7e3952203c771309d2ac16fd467ca07925312176a101c9e78c14318b752b"),
                        ("writer.inc","250c7a146849e21bb8b69e43c309df1f052dc034a0c9baa6da95e991e0bdc64c")):
        assert sha256((host/"src"/name).read_bytes()).hexdigest()==digest
    with (host/"src/proof_ledger.c").open("a") as out:
        out.write('\n#include "ledger_session.inc"\n')
    with (host/"src/proof_ledger.h").open("a") as out:
        out.write("\nbool pl_session_idle(const struct pl_ledger *);\n"
                  "bool pl_retire_session(struct pl_ledger *,unsigned,uint32_t);\n")
    assert (host/"src/thermal.c").read_bytes()==(here.parent/"campaign-authority-source-v1/thermal.c").read_bytes()
    # Isolate the candidate header and implementation from frozen sources.
    for name,digest in [("reactor.h","ee728b12edd1629aab02fd3fa4638756c5fa0d4566d10982f0640b938b269057"),
                        ("reactor.c","2111837d597c0bbd589fddb7585bae0032cfbdf230b94530e74bb9b8bf6d3a6b")]:
        raw=(host/"src"/name).read_text().encode()
        assert sha256(raw).hexdigest()==digest
        (root/name).write_bytes(raw)
    sp.run(["patch","--batch","--fuzz=0","-p1","-i",here/"owner-reactor.patch"],cwd=root,check=True,stdout=sp.PIPE)
    adapter=here.parent/"campaign-host-adapter-v1"
    # Only modify the private build copy. Hook after gp_reply consumes a pending ID.
    scheduler=host/"src/scheduler.c"
    if sha256(scheduler.read_bytes()).hexdigest()!="cfd5b14549608bf64ac44177668e17dff82136a2a34cdb535d0b239c8d6bccb8":
        raise ValueError("unexpected scheduler source")
    text=scheduler.read_text()
    point="        return SC_RECEIPT;"
    if text.count(point)!=1: raise ValueError("scheduler receipt hook")
    if pool_patch is not None:
        text=text.replace(point, """        extern void mining_receipt(const struct gp_receipt *,unsigned);
        mining_receipt(&s->last,m.kind==GPP_ACCEPT?1:m.kind==GPP_STALE?3:2);
""" + point)
    scheduler.write_text(text.replace(point, """        extern void foreground_receipt(struct native_host *,const struct gp_receipt *,bool,bool);
        foreground_receipt(s->host,&s->last,m.kind==GPP_ACCEPT,m.kind==GPP_STALE);
""" + point))
    parser=host/"src/pool_parser.c"
    assert sha256(parser.read_bytes()).hexdigest()=="6ffee36d6a8b4fa6bef23d378d6457029b0e9f428f6eb0c31526975c4b280e5d"
    verify=here.parents[2]/"g1m-custom-firmware/experimental/continuous-host"
    proof=verify/"proof_math_lane_agnostic.c"
    assert sha256(proof.read_bytes()).hexdigest()=="5c608834d4333d0b4c6633796cb9cdf1d881a0925f3c79503a7dde4feff02600"
    emit(root)
    sensor=here.parent/"campaign-sense-host-v2"
    for name,digest in [("sense_host.c","79204f7b03d99a182023946ed55d1f324b962e04048d13708b60ef83f64c5385"),
                        ("sense_host.h","d47824e614d2b617426ddfdd51d48a4296cabd9c5885a5b69090928bbf679385")]:
        raw=(sensor/name).read_bytes()
        assert sha256(raw).hexdigest()==digest
        (root/name).write_bytes(raw)
    # Same pointer/read transaction and timing rules for the six receipt reads.
    text=(root/"sense_host.c").read_text()
    part=text[text.index("static bool word("):text.index("/* An odd")]
    part=part.replace("word(struct g1_sense *s,unsigned index","receipt_word(struct g1_sense *s,uint32_t address")
    part=part.replace("BASE+4*(index==CLOSE_SEQ?SEQ:index)","address")
    (root/"receipt_word.inc").write_text(part)
    custody=here.parent/"campaign-linux-custody-v1"
    for name,digest in [("linux_custody.c","db1882c0c7426fa7aec25f8e3a71bd565eaf443d44699a9259a94f64bed8391f"),
                        ("linux_custody.h","17f54075e94dac7994fea2d4343afe5e5b78c44264d53202ad57433002eeb5f7")]:
        assert sha256((custody/name).read_bytes()).hexdigest()==digest
    (root/"linux_custody.c").write_bytes((custody/"linux_custody.c").read_bytes())
    sp.run(["patch","--batch","--fuzz=0","-p1","-i",here/"paired.patch"],cwd=root,check=True,stdout=sp.PIPE)
    tach=here.parent/"campaign-live-tach-v1"
    for name,digest in [("tach.c","4d6c4365b10220193aa378df68f5819b7c5f0e6f7ff034890aa1235fb00957d2"),
                        ("tach.h","28f1b2acf081377201f50f47dde494cba42509068848c3a6101248ecfcc79ae8")]:
        assert sha256((tach/name).read_bytes()).hexdigest()==digest
    for source,pin in {
        "campaign-linux-core-v1/core_bus.h":"e010e3135dac6f3dc6c8d44d76785e3f5820de59b9d39846647fdf5d8242f98f",
        "campaign-bridge-owner-v1/bridge_owner.h":"5b78b08553b78890f2902f467dba9f24f6856b37e1a4818e3b5631c212ae6051",
        "campaign-bridge-owner-v1/bridge_owner.c":"e42938a5d9e96cf35758fdd9244d7f1f2955506e9f0b782b920ae4d25099f0fe",
        "campaign-issue-reader-v1/issue_reader.h":"3e57f0f0a27db4e9bab613900c45f1f69451bcd468af098efa1aa8577a09f9d5",
        "campaign-issue-reader-v1/issue_reader.c":"9885a7f9dcd99c3bf5ffcd50b5d9d5742d99f2a5f8a4a70efc69feae4cf08fd4",
    }.items():
        raw=(here.parent/source).read_bytes()
        assert sha256(raw).hexdigest()==pin
        (root/Path(source).name).write_bytes(raw)
    cold=(here.parent/"campaign-owner-v2/command.inc").read_bytes()
    assert sha256(cold).hexdigest()=="ff2c80a268adb30a90dc2b42e8be50a5f0eed0f2712a45e1ce250f066342649f"
    (root/"cold_command.inc").write_bytes(cold[:cold.index(b"static bool command_idle")])
    includes=["-I",tach,"-I",custody,"-I",root,"-I",pool,"-I",host/"src","-I",host/"protocol","-I",verify,
              "-I",here,"-I",adapter,"-DWRITER=1","-DPATCH=1"]
    flags=[compiler,"-std=c11","-Wall","-Wextra","-Werror","-O2","-pthread",*includes]
    if review_pin is not None:
        if restart is not None:
            raise ValueError("ambiguous image")
        review_pin(root)
        flags.append("-DG1_RESTART_PIN")
    if restart is not None:
        from restart_reference import emit_reference
        emit_reference(root,restart)
        flags.append("-DG1_RESTART_PIN")
    core=root/"core.o"
    sp.run([*flags,"-r",root/"reactor.c",root/"bridge_owner.c","rail_bus.c","rail_provider.c",
            *sorted(p for p in (host/"src").glob("*.c") if p.name!="reactor.c"),
            host/"protocol/wire.c",proof,"parent_health.c","uart_guard.c","activation.c","foreground.c","startup.c","rail_service.c","runtime.c","launch.c","connection.c",
            "pool_settings.c","images.c","transfer.c","boot_bridge.c","bundle.c","reviewed.c","owner.c","power.c",
            "-o",core],cwd=here,check=True)
    # Keep device observers separate so offline links can substitute hardware
    # without replacing the supervisor or worker transport.
    return includes,[core,root/"issue_reader.c",tach/"tach.c",root/"linux_custody.c"],adapter/"uart_linux.c"

if __name__=="__main__":
    if not __debug__: raise SystemExit("assertions required")
    restart=None
    if sys.argv[1:2]==["--restart"]:
        from restart_reference import RESTART_SIZE
        restart=sys.stdin.buffer.read(RESTART_SIZE+1)
        del sys.argv[1]
    if len(sys.argv)>2: raise SystemExit("runtime_build.py [new-output.o]")
    with tempfile.TemporaryDirectory() as folder:
        root=Path(folder)
        inc,core,uart=build_core(root,arm,restart)
        out=root/"runtime.o"
        sp.run([arm,*inc,"-std=c11","-Wall","-Wextra","-Werror","-O2","-pthread","-r",
                "control.c","linux_io.c","linked.c","debug_child.c","device.c","activation_loop.c",uart,here.parent/"campaign-pool-adapter-v1/pool_connect.c",*core,"-o",out],
               cwd=here,check=True)
        nm=arm.with_name(arm.name[:-3]+"nm")
        names={l.split()[-1] for l in sp.check_output([nm,out],text=True).splitlines() if l.split()}
        assert {"linux_bridge_prepare","linked_bridge_prepare","linked_select_capture","debug_roll_spawn","debug_spawn","debug_check","debug_retire","linked_prepare","linked_admission","owner_start_snapshot","owner_start_current","linked_parent_run","linked_worker_arm","worker_link_run","worker_link_prepare","worker_link_child","worker_link_parent","parent_health_observe","pulse_publish","uart_guard_grant","uart_guard_consume","uart_guard_request","uart_parent_run","uart_parent_idle","uart_guard_retire","paired_check","linux_io_bind","device_step","owner_idle_turn","activation_active","activation_turn","foreground_begin","foreground_turn","startup_turn","startup_wait","rail_service","rs_issue","rs_read","runtime_attach","runtime_work","runtime_login","gu_attach","control_poll"}<=names
        assert not names.intersection({"main","test_attach","test_work","__wrap_g1_pool_open","early_job"})
        if len(sys.argv)==2:
            with Path(sys.argv[1]).open("xb") as target:
                target.write(out.read_bytes())
        print("ARM runtime object",out.stat().st_size,"bytes, no test entry")
