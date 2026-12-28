"""Differential hybrid/source MMIO fixtures. Elapsed and silicon behavior are mocked."""

from hashlib import sha256
import os
from pathlib import Path

HERE = Path(__file__).resolve().parent
WRAPPERS = """
static void trace(uint32_t op, uint32_t address, uint32_t value)
{
    uint32_t row[3] = {op, address, value};
    register long a0 __asm__("a0") = 1;
    register uintptr_t a1 __asm__("a1") = (uintptr_t)row;
    register long a2 __asm__("a2") = sizeof(row);
    register long a7 __asm__("a7") = 64;
    __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
}
uint32_t async_host_read32(uint32_t address)
{
    uint32_t value = fixture_read32(address); trace(0, address, value); return value;
}
void async_host_write32(uint32_t address, uint32_t value)
{
    trace(1, address, value); fixture_write32(address, value);
}
uint8_t async_host_read8(uint32_t address)
{
    uint8_t value = fixture_read8(address); trace(2, address, value); return value;
}
void async_host_write8(uint32_t address, uint8_t value)
{
    trace(3, address, value); fixture_write8(address, value);
}
"""


def linux(path):
    return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)


def bootstrap_controls(work, source, flags, tool, command, prefix):
    tests = source.parent / "tests"
    reference = tests / "reference"
    link = [tool("gcc"), *flags, "-I", str(source), "-nostdlib", "-static",
            "-Wl,--gc-sections,--no-relax,--build-id=none,-e,_start"]
    command([*link, str(tests / "bootstrap_probe.c"), str(source / "bootstrap.c"),
             str(source / "memory.c"), "-lgcc", "-o", "bootstrap-control.elf"], work)
    command([*prefix, "qemu-riscv32", linux(work / "bootstrap-control.elf")], work)
    names = ("g1_initialize_adc_baseline", "g1_validate_adc_trims", "g1_clock_adc_startup",
             "g1_sensor_convert", "g1_sample_sensor0_bcd", "g1_sample_sensor1_bcd")
    renames = [f"-D{name}={'reference_convert' if name == 'g1_sensor_convert' else 'reference_' + name}"
               for name in names]
    command([tool("gcc"), *flags, "-I", str(reference), *renames, "-c", str(reference / "calibration.c"),
             "-o", "reference.o"], work)
    command([*link, str(tests / "sensor_equivalence.c"), "reference.o", str(source / "calibration.c"),
             str(source / "app_softfloat.c"), str(source / "memory.c"), "-lgcc", "-o", "sensor-control.elf"], work)
    command([*prefix, "qemu-riscv32", linux(work / "sensor-control.elf")], work)


def original_timer_runtime(work, source):
    original = (source / "runtime.c").read_text(encoding="ascii")
    start = "    uint32_t remaining = 0x4000000u;\n    while (mcu_read32(RAM_TIMER0_TICK) < target) {"
    tail = "            for (;;) {}\n        }"
    begin = original.index(start)
    end = original.index(tail, begin) + len(tail)
    original = original[:begin] + (
        "    while (mcu_read32(RAM_TIMER0_TICK) < target) {\n"
        "        /* Original has no timeout or wrap-aware subtraction. */"
    ) + original[end:]
    raw = original.encode("ascii")
    if sha256(raw).hexdigest() != "ff0587eac6428496d380a7b78f91cc538c199b844a62294b6a97d66bec16584b":
        raise ValueError("derived hybrid initializer runtime differs from frozen source")
    file = work / "reference_runtime.c"
    file.write_bytes(raw)
    return file


RESET_IO = """
static uint32_t reset_control = 0x40u;
uint32_t mcu_read32(uint32_t address)
{
    trace(0, address, reset_control);
    return reset_control;
}
void mcu_write32(uint32_t address, uint32_t value)
{
    if (address == 0x400000a0u) reset_control = value;
    trace(1, address, value);
}
"""


def with_reset(subdir, fixture, initializer, source, flags, tool, command):
    stub = "void g1_reset_asic_gates(void) { ++resets; }"
    if fixture.count(stub) != 1:
        raise ValueError("watchdog reset stub anchor differs")
    fixture = fixture.replace(stub, "void probe_reset_asic_gates(void);\n"
                             "void g1_reset_asic_gates(void) { ++resets; probe_reset_asic_gates(); }")
    command([tool("gcc"), *flags, "-I", str(source), "-Dg1_reset_asic_gates=probe_reset_asic_gates",
             "-c", str(initializer), "-o", "asic-reset.o"], subdir)
    return fixture, RESET_IO, ["asic-reset.o", "-Wl,--gc-sections"]


def with_unique_work(fixture):
    # Frozen hour fixture XORs a byte and can repeat it on nonconsecutive generations.
    # Apply these exact fixture-only substitutions to both sides of the differential.
    for old, new in (("work[2]=work[3]=0;", "work[2]=work[3]=0; work[10]=1;"),
                     ("work[10]^=0x5a;", "work[10]=2;"),
                     ("work[10]^=(uint8_t)generation;", "work[10]=(uint8_t)generation;")):
        if fixture.count(old) != 1:
            raise ValueError(f"hour work fixture anchor differs: {old}")
        fixture = fixture.replace(old, new)
    return fixture


def verify(work, hybrid, core, source, flags, tool, command, *, real_reset=False, unique_work=False):
    import subprocess
    prefix = ["wsl", "-e"] if os.name == "nt" else []
    init_traces = []
    async_traces = []
    for label, initializer, runtime in (("hybrid", original_timer_runtime(work, source), hybrid / "async_runtime.c"),
                                        ("source", source / "runtime.c", work / "async_runtime.c")):
        subdir = work / label
        subdir.mkdir()
        host_executable = linux(subdir / "init_replay")
        host_sources = (HERE / "init_replay.c", HERE / "handoff.c", initializer, source / "asic.c")
        command([*prefix, "cc", "-O2", "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                 "-DSOURCE_A4_POLL_LIMIT=32", "-I", linux(source), *map(linux, host_sources),
                 "-o", host_executable], subdir)
        init_traces.append(command([*prefix, host_executable], subdir))
        if label == "source":
            command([*prefix, host_executable, "a4"], subdir)

        (subdir / "async_runtime.c").write_bytes(runtime.read_bytes())
        fixture = (hybrid / "rv32_timer_probe.c").read_text(encoding="ascii")
        if unique_work:
            fixture = with_unique_work(fixture)
        for kind, method in (("uint32_t", "read32"), ("void", "write32"), ("uint8_t", "read8"), ("void", "write8")):
            old = f"{kind} async_host_{method}("
            if fixture.count(old) != 1:
                raise ValueError(f"mock fixture anchor drift in {old}")
            fixture = fixture.replace(old, f"static {kind} fixture_{method}(")
        extra_code, extra_link = "", []
        if real_reset:
            fixture, extra_code, extra_link = with_reset(subdir, fixture, initializer, source, flags, tool, command)
        (subdir / "probe.c").write_bytes((fixture + WRAPPERS + extra_code).encode("ascii"))
        command([tool("gcc"), *flags, "-O2", "-nostdlib", "-static", "-I", str(core),
                 "-Wl,-e,_start,--no-relax,--build-id=none", "probe.c", str(core / "async_core.c"),
                 *extra_link, "-o", "probe.elf"], subdir)
        run = subprocess.run([*prefix, "qemu-riscv32", linux(subdir / "probe.elf")],
                             cwd=subdir, capture_output=True, check=True, timeout=15)
        async_traces.append(run.stdout)
        (subdir / "async.trace").write_bytes(run.stdout)
    if init_traces[0] != init_traces[1] or len(init_traces[0].splitlines()) < 838:
        raise ValueError("hybrid/source initializer trace differs")
    if async_traces[0] != async_traces[1] or len(async_traces[0]) < 1000 or len(async_traces[0]) % 12:
        raise ValueError("hybrid/source async ordered MMIO trace differs")
    bootstrap_controls(work, source, flags, tool, command, prefix)
    return {"initializer_exact_mock_transactions": len(init_traces[0].splitlines()),
            "initializer_trace_sha256": sha256(init_traces[0].encode()).hexdigest(),
            "async_exact_mock_transactions": len(async_traces[0]) // 12,
            "async_trace_sha256": sha256(async_traces[0]).hexdigest(),
            "bootstrap_mock_rails_clocks_adc": "pass",
            "source_reference_adc_conversion_inputs": 4093,
            "source_a4_mock_cases": ["exact", "wrong CRC", "incomplete", "trailing byte", "TX never ready"]}
