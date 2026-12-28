"""Run the isolated source-only bootstrap model on RV32I QEMU."""
from pathlib import Path
import sys
import subprocess

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from build import FLAGS, tool

REFERENCE = ROOT / "tests" / "reference"


def run(*arguments):
    completed = subprocess.run([str(item) for item in arguments],
                               capture_output=True, text=True)
    if completed.returncode:
        raise subprocess.CalledProcessError(
            completed.returncode, [str(item) for item in arguments],
            output=completed.stdout, stderr=completed.stderr)
    return completed.stdout


def qemu(elf):
    if sys.platform == "win32":
        linux_path = run("wsl", "--exec", "wslpath", "-u", elf).strip()
        run("wsl", "--exec", "qemu-riscv32", linux_path)
    else:
        run("qemu-riscv32", elf)

if __name__ == "__main__":
    elf = ROOT / "build" / "bootstrap-probe.elf"
    elf.parent.mkdir(exist_ok=True)
    try:
        run(tool("gcc"), *FLAGS, "-nostdlib", "-static",
            "-Wl,--gc-sections,--no-relax,--build-id=none,-e,_start",
            "-I", ROOT / "src", ROOT / "tests" / "bootstrap_probe.c",
            ROOT / "src" / "bootstrap.c", ROOT / "src" / "memory.c", "-lgcc", "-o", elf)
    except subprocess.CalledProcessError as error:
        print(error.stderr or error.output)
        raise
    qemu(elf)
    reference = ROOT / "build" / "reference-calibration.o"
    local = ROOT / "build" / "local-calibration.o"
    names = ("g1_initialize_adc_baseline", "g1_validate_adc_trims", "g1_clock_adc_startup",
             "g1_sensor_convert", "g1_sample_sensor0_bcd", "g1_sample_sensor1_bcd")
    renames = [f"-D{name}={'reference_convert' if name == 'g1_sensor_convert' else 'reference_' + name}"
               for name in names]
    run(tool("gcc"), *FLAGS, "-I", REFERENCE, *renames, "-c", REFERENCE / "calibration.c", "-o", reference)
    run(tool("gcc"), *FLAGS, "-I", ROOT / "src", "-c", ROOT / "src" / "calibration.c", "-o", local)
    sensor_elf = ROOT / "build" / "sensor-equivalence.elf"
    run(tool("gcc"), *FLAGS, "-I", ROOT / "src", "-nostdlib", "-static",
        "-Wl,--gc-sections,--no-relax,--build-id=none,-e,_start",
        ROOT / "tests" / "sensor_equivalence.c", local, reference,
        ROOT / "src" / "app_softfloat.c", ROOT / "src" / "memory.c", "-lgcc", "-o", sensor_elf)
    qemu(sensor_elf)
    print("PASS regulator C0/B4/fallback, board setpoints, clock/ADC paths; sensor conversion equals original across 4093 inputs")
