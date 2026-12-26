"""Commissioning only. No automatic or manual mining admission."""
from pathlib import Path
import os
import json
import subprocess as sp
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
BRIDGE = ("usr/bin/g1-railmon", "usr/bin/custom-mcu-read")
OWNER = "usr/bin/g1-cooling"
SERVICE = "etc/init.d/g1-cooling"
LINK = "etc/rc.d/S98g1-cooling"
BOOT = b"""#!/bin/sh /etc/rc.common
START=98
USE_PROCD=1
start_service() {
    procd_open_instance "maximum"
    procd_set_param command /usr/bin/g1-cooling
    procd_set_param respawn 3600 2 5
    procd_close_instance
}
"""
INHIBIT = b"""#!/bin/sh /etc/rc.common
START=99
start() { echo 'Cooling commissioning only. Mining inhibited.' >&2; return 1; }
stop() { return 0; }
restart() { start; }
"""


def stage(root, changes):
    src = HERE/"cooling_owner.c"
    compiler = os.environ.get("ARM_CC", "arm-linux-gnueabihf-gcc")
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O2"]
    changes["etc/init.d/custom-miner"] = INHIBIT
    for name in ("custom-pwmctl", "g1m-miner-supervisor"):
        changes["usr/bin/"+name] = b"#!/bin/sh\nexit 1\n"
    for path in BRIDGE:
        changes[path] = b"#!/bin/sh\nexit 1\n"
    with TemporaryDirectory() as tmp:
        # Bind the runtime check to the exact bytes installed by this build.
        header = Path(tmp)/"inhibit_paths.h"
        header.write_text("static const char *const inhibited[][2]={\n" +
            "".join("{"+json.dumps(k)+","+json.dumps(changes[k].decode("ascii"))+"},\n"
                    for k in ("etc/init.d/custom-miner","usr/bin/custom-pwmctl",
                              "usr/bin/g1m-miner-supervisor", *BRIDGE))+"};\n" +
            "static const unsigned bridge_count="+str(len(BRIDGE))+";\n")
        flags.extend(["-I",str(tmp)])
        obj, test, arm = [Path(tmp)/name for name in ("fake.o", "test", "owner")]
        sp.run(["cc", *flags, "-DOFFLINE_PWM_TEST", "-Dioctl=g1_fake_ioctl",
                "-Dclose=g1_fake_close", "-c", src, "-o", obj], check=True)
        fixture = HERE/"pwm_source_fixture.c"
        if not fixture.exists():
            fixture = HERE.parent/"stage-stripped-fan-review-v1/pwm_source_fixture.c"
        sp.run(["cc", obj, fixture,
                "-Wl,--wrap=open", "-o", test], check=True)
        for i in range(4):
            for bit, stage_name in enumerate(("open", "period", "duty", "enable", "close")):
                out = sp.run([test], env={"G1_FAKE_FAIL":f"{i+1}:{stage_name}"},
                             capture_output=True, text=True)
                mask = 1 << (8*i+bit)
                if (out.returncode != 1 or not out.stdout.endswith(f"mask={mask:08x}\n")
                        or out.stdout.count("OPEN ") != 4 or out.stdout.count(" enable ") !=
                        (4 if bit >= 3 else 3)):
                    raise ValueError("channel failure propagation")
        if not sp.check_output([test], env={}).endswith(b"mask=00000000\n"):
            raise ValueError("nominal PWM mask")
        feedback = Path(tmp)/"feedback"
        sp.run([compiler, *flags, "-static", HERE/"cooling_feedback_check.c", "-o", feedback], check=True)
        sp.run(["qemu-arm", feedback], cwd=tmp, check=True, timeout=10)
        sp.run([compiler, *flags, "-static", "-s", src, "-o", arm], check=True)
        changes[OWNER] = arm.read_bytes()
    changes[SERVICE] = BOOT
    for data in (BOOT, INHIBIT):
        sp.run(["sh", "-n"], input=data, check=True)
    (root/LINK).symlink_to("../init.d/g1-cooling")
    print("All four channels attempted across 20 injected failures and nominal operation")
    return {LINK}
