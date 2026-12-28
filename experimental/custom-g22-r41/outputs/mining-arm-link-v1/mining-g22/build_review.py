"""Build a guarded RV32 ELF and matching offline receipt reference. No device access."""
from pathlib import Path
import hashlib
import os
import json
import shutil
import sys
import tempfile

here = Path(__file__).resolve().parent
base = here.parent / "standby-v1"
sys.path.insert(0, str(base))
from adc_boundary import replace


def build(dest):
    if not __debug__ or dest.exists():
        raise ValueError("requires assertions and an unused output directory")
    # Reuse the existing ADC, staged launch, restart session and early
    # refusal checks on private inputs. The new leaf has a new link PC.
    src = (base / "session_build.py").read_text()
    src = replace(src, 'assert clock==0x368c, hex(clock)', 'assert clock==CLOCK, hex(clock)')
    # R37 crosses the signed 12-bit JALR boundary. Verify both linked
    # instructions at their original PCs against the pinned leaf.
    src = replace(src, "displacement=clock-0x2d0-0x3000",
                  "upper=(clock-0x2d0+2048)&~4095; displacement=clock-0x2d0-upper")
    src = replace(src, "0<=displacement<2048", "-2048<=displacement<2048 and upper==0x4000")
    src = replace(src, "0x00003097,(displacement<<20)", "(upper|0x97),((displacement&4095)<<20)")
    src = replace(src, "            result = g22.audit(work)", """
            __import__("subprocess").run(["git","apply","--ignore-space-change",str(candidate_dir/"recovery.patch")],cwd=root/"mcu",check=True)
            __import__("subprocess").run(["git","apply","--ignore-space-change",str(candidate_dir/"query-expiry.patch")],cwd=root/"mcu",check=True)
            __import__("subprocess").run(["git","apply","--ignore-space-change",str(candidate_dir/"result-priority.patch")],cwd=root/"mcu",check=True)
            __import__("subprocess").run(["git","apply","--ignore-space-change",str(candidate_dir/"graph-window.patch")],cwd=root/"mcu",check=True)
            __import__("subprocess").run(["git","apply","--ignore-space-change",str(candidate_dir/"launch-graph.patch")],cwd=root/"mcu",check=True)
            shutil.copyfile(candidate_dir/"poll.c", root/"mcu/clock_unbound.c")
            header = root/"mcu/cadence.h"
            # The existing engine clears the entire runtime state at session
            # entry. Carry only the last committed tick, never a stale reading.
            assert "for (unsigned i = 0; i < sizeof *s; ++i) clear[i] = 0;" in (root/"mcu/foreground.inc").read_text()
            raw = replace(header.read_text(), "bool tc_read(struct tc_reading *out);",
                          "bool tc_read(struct tc_reading *out, uint32_t previous);")
            header.write_text(replace(raw, "tc_read(&r)", "tc_read(&r,c->tick)"))
            result = g22.audit(work)""")
    src = replace(src, '            if adc_review is not None:\n                return dict(result,session=', """
            assert " tc_read" in symbols and " independent_sample" in symbols
            shutil.copyfile(work/"app.elf", review/"mining.review.elf")
            from receipt_loader import linked
            loader=linked(work,code)
            result["loader_sha256"]=__import__("hashlib").sha256(loader).hexdigest()
            result["loader_bytes"]=len(loader)
            (review/"pair.review").write_bytes(code+loader)
            if adc_review is not None:
                return dict(result,session=""")
    with tempfile.TemporaryDirectory() as tmp:
        review = Path(tmp)
        namespace = dict(__file__=str(base/"session_build.py"), __name__="review", CLOCK=0x3c80,
                         candidate_dir=here, review=review, replace=replace)
        exec(compile(src,namespace["__file__"],"exec"),namespace)
        # Frozen source and build outputs live outside sparse worktrees.
        import receipt_loader
        receipt_loader.base=here.parents[1]/"parallel-engineering/asic-engine/g22_first_staged_v1"
        result = namespace["inspect"](None,adc_review="candidate")
        result.update(profile="elapsed-watchdog-timer0-unqualified", witness="unavailable",
                      elf_sha256=hashlib.sha256((review/"mining.review.elf").read_bytes()).hexdigest())
        (review/"review.json").write_text(json.dumps(result,indent=2)+"\n")
        shutil.copytree(review,dest)
        print(result)


if __name__=="__main__":
    os.environ.setdefault("G22_BOOT_ADAPTERS", str(here.parent / "perf-engine/build"))
    os.environ.setdefault("G1M_CUSTOM_FIRMWARE_ROOT", str(here.parents[2] / "g1m-custom-firmware"))
    build(Path(sys.argv[1]))
