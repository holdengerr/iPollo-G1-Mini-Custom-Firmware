"""Isolated source candidate. No firmware packaging or hardware I/O."""
from pathlib import Path
from hashlib import sha256
from tempfile import TemporaryDirectory
from subprocess import run

here=Path(__file__).resolve().parent
app=here.parent/"campaign-g22-app-v1/mcu"
src=here.parents[2]/"g1m-custom-firmware/experimental/g22-bootstrap/src"
def pinned(path,digest):
    b=path.read_bytes()
    if sha256(b).hexdigest()!=digest: raise ValueError(path)
    return b.decode("ascii")
def replace(s,a,b):
    if s.count(a)!=1: raise ValueError(a)
    return s.replace(a,b)
def terminal_sequence(path):
    s=path.read_text()
    return replace(s,"    g1_sense_ram.session=0;","""    g1_sense_ram.session=0;
    sense_order();
    /* Terminal only. Closing sequence reads must see invalidation too. */
    g1_sense_ram.seq=0;""")

def candidate(temp):
    boot=pinned(app/"bootstrap.c","ce13e7278141a61166400d1dc6c99c79185cb21cf1c9868325b32f8c6d874269")
    boot=replace(boot,"static uint32_t adc_calibrate","static bool adc_calibrate")
    boot=replace(boot,"uint32_t base, uint32_t prior","uint32_t base, uint32_t *baseline")
    boot=replace(boot,"uint32_t sum = prior;","uint32_t sum = 0;")
    boot=replace(boot,"return sum - 0x800u;","""if (!sum || sum == 4u * 0x3ffu) return false;
    *baseline += sum - 0x800u;
    return true;""")
    boot=replace(boot,"""uint32_t baseline = adc_calibrate(io, ADC0, 0);
    baseline = adc_calibrate(io, ADC1, baseline);""","""uint32_t baseline = 0;
    if (!adc_calibrate(io, ADC0, &baseline) || !adc_calibrate(io, ADC1, &baseline))
        return BOOT_ADC_READ;""")
    cal=pinned(src/"calibration.c","fc831e04a2e911da33509753ba5ce8d20ecf8760a91898383aeb687ec2d9363e")
    cal=replace(cal,"    uint32_t value = g1_sensor_convert(","""    if (!samples || samples == 4u * 0x3ffu) {
        mcu_write32(control, 5);
        return UINT16_MAX; /* Invalid BCD on both display and protection paths. */
    }
    uint32_t value = g1_sensor_convert(""")
    (temp/"sense.inc").write_text(terminal_sequence(app/"sense.inc"))
    (temp/"bootstrap.c").write_text(boot)
    (temp/"calibration.c").write_text(cal)

if __name__=="__main__":
    arm=here.parents[2]/"tools/arm-gnu/arm-gnu-toolchain-15.2.rel1-x86_64-arm-none-linux-gnueabihf/bin/arm-none-linux-gnueabihf-gcc"
    with TemporaryDirectory() as d:
        t=Path(d)
        candidate(t)
        for cc,runner in (("gcc",[]),(arm,["qemu-arm"])):
            for changed in (False,True):
                opts=["-DCANDIDATE","-I",t] if changed else []
                out=t/"test"
                run([cc,"-static","-Wall","-Wextra","-Werror","-O2","-ffunction-sections",
                     "-Wl,--gc-sections",*opts,"-I",app,"-I",src,here/"adc_boundary.c",
                     (t if changed else app)/"bootstrap.c",(t if changed else src)/"calibration.c",src/"app_softfloat.c","-o",out],check=True)
                run([*runner,out],check=True)
