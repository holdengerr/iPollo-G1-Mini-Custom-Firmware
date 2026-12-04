"""Build and replay the held after-ACK candidate from hash-pinned hour-v8."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
STEM = "a4-async-timer3-hour-v9-continue-after-ack-v1"
HOUR_V8 = "a4-async-timer3-hour-v8-bounded240.bin"
DEFAULT_TOOL_DIR = Path("C:/Espressif/tools/riscv32-esp-elf/esp-14.2.0_20251107/"
                        "riscv32-esp-elf/bin")
EXPECTED = json.loads((HERE / "expected.json").read_text(encoding="ascii"))
FLAGS = ("-march=rv32i_zicsr", "-mabi=ilp32", "-mno-relax", "-msmall-data-limit=0",
         "-std=c11", "-Os", "-Wall", "-Wextra", "-Werror", "-g0", "-ffreestanding",
         "-fno-builtin", "-ffunction-sections", "-fdata-sections", "-fstack-usage")
TABLE_INIT = b"""    la    t0, work_address_table
    lui   t1, 0x41000
    addi  t2, t1, 0x90
    sw    t2, 0(t0)
    addi  t2, t1, 0x94
    sw    t2, 4(t0)
    addi  t2, t1, 0x28
    sw    t2, 8(t0)
    addi  t2, t1, 0x2c
    sw    t2, 12(t0)
"""


def replace(source, old, new):
    if source.count(old) != 1:
        raise ValueError(f"Expected exactly one source anchor: {old}")
    return source.replace(old, new)


def materialize(folder, sources):
    for name, content in sources.items():
        (folder / name).write_bytes(content)
    header = folder / "async_core.h"
    source = replace(header.read_text(), "struct async_core {", """enum {
    ASYNC_PROOF_BYTES = 176,
    ASYNC_RESULTS_PER_GENERATION = 4,
    ASYNC_DUPLICATE_LIMIT = 8
};

struct async_core {""")
    source = replace(source, "    struct async_ops ops;", """    struct async_ops ops;
    uint8_t result_count;
    uint8_t duplicate_count;
    uint8_t proofs[ASYNC_RESULTS_PER_GENERATION][ASYNC_PROOF_BYTES];""")
    source = replace(source, "ASYNC_EVENT_RECEIVED = 6 };",
                     "ASYNC_EVENT_RECEIVED = 6, ASYNC_EVENT_CONTINUE = 7 };")
    header.write_text(source, newline="\n", encoding="ascii")

    core = folder / "async_core.c"
    source = replace(core.read_text(), "    core->generation = core->previous_generation = 0;",
                     """    core->generation = core->previous_generation = 0;
    core->result_count = core->duplicate_count = 0;""")
    source = replace(source, "    core->generation = generation;",
                     """    core->generation = generation;
    core->result_count = core->duplicate_count = 0;""")
    source = replace(source, """    if (!core->ops.collect(core->ops.context, frame) ||
        !core->ops.send(core->ops.context, frame))
        return fail(core);""", """    if (core->result_count >= ASYNC_RESULTS_PER_GENERATION ||
        !core->ops.collect(core->ops.context, frame))
        return fail(core);
    for (unsigned i = 0; i < core->result_count; ++i) {
        if (!identical(frame + 4, core->proofs[i], ASYNC_PROOF_BYTES))
            continue;
        if (++core->duplicate_count >= ASYNC_DUPLICATE_LIMIT)
            return fail(core);
        if (core->ops.event)
            core->ops.event(core->ops.context, core->generation, ASYNC_EVENT_CONTINUE);
        return true;
    }
    if (!core->ops.send(core->ops.context, frame))
        return fail(core);
    copy_bytes(core->proofs[core->result_count++], frame + 4, ASYNC_PROOF_BYTES);""")
    source = replace(source, """    core->phase = ASYNC_IDLE;
    if (core->ops.event) {""", """    if (core->result_count < ASYNC_RESULTS_PER_GENERATION) {
        core->phase = ASYNC_RUNNING;
        if (core->ops.event)
            core->ops.event(core->ops.context, core->generation, ASYNC_EVENT_CONTINUE);
        return true;
    }
    core->phase = ASYNC_IDLE;
    if (core->ops.event) {""")
    core.write_text(source, newline="\n", encoding="ascii")

    runtime = folder / "async_runtime.c"
    source = replace(runtime.read_text(),
                     "        if (s->core.phase == ASYNC_RUNNING || s->core.phase == ASYNC_ACK_PENDING) {",
                     """        /* Preserve the continuation witness during ordinary timer service.
         * Timer limit/fault publications and the actual service are unchanged. */
        if ((s->core.phase == ASYNC_RUNNING && s->core.result_count == 0u) ||
            s->core.phase == ASYNC_ACK_PENDING) {""")
    source = replace(source, """static bool accept_reply(void *context, uint32_t generation)
{
    struct runtime_state *s = context;
    (void)generation;
    uint8_t frame[8] = {0xff, 0x55, 1, s->core.current[3], 0xa1, 0xa1, 0, 0};""",
                     """static bool send_work_reply(uint8_t node, uint8_t status)
{
    uint8_t frame[8] = {0xff, 0x55, 1, node, status, status, 0, 0};""")
    source = replace(source, "static bool ready_once(void *context, bool *ready)",
                     """static bool accept_reply(void *context, uint32_t generation)
{
    struct runtime_state *s = context;
    (void)generation;
    return send_work_reply(s->core.current[3], 0xa1u);
}

static bool ready_once(void *context, bool *ready)""")
    source = replace(source, """    (void)context;
    if (code == ASYNC_EVENT_ARM && generation > MAX_WORK_GENERATIONS) return;""",
                     """    struct runtime_state *s = context;
    if (code == ASYNC_EVENT_ARM && generation == 1u) {
        write32(RESULT_SLOT, UINT32_C(0x4dca0100));
        return;
    }
    if (code == ASYNC_EVENT_CONTINUE) {
        write32(RESULT_SLOT, UINT32_C(0x4dca0000) | (generation << 8) | s->core.result_count);
        return;
    }
    if (code == ASYNC_EVENT_ARM && generation > MAX_WORK_GENERATIONS) return;""")
    source = replace(source, """            if (s->core.generation < MAX_WORK_GENERATIONS)
                (void)async_accept_work(&s->core, s->core.generation + 1u, s->input);""",
                     """            if (s->core.phase == ASYNC_ACK_PENDING) {
                uint16_t expected = (uint16_t)s->input[258] << 8 | s->input[259];
                if (s->input[3] == 0u && crc16(s->input + 2, ASYNC_WORK_BYTES - 4) == expected &&
                    !send_work_reply(0u, 0xb2u)) {
                    s->core.phase = ASYNC_FAULT;
                    event(s, s->core.generation, ASYNC_EVENT_FAULT);
                }
            } else if (s->core.generation < MAX_WORK_GENERATIONS) {
                (void)async_accept_work(&s->core, s->core.generation + 1u, s->input);
            }""")
    source = replace(source, "        if (state.core.phase == ASYNC_RUNNING && !async_poll_once(&state.core)) {",
                     """        if (state.core.phase == ASYNC_FAULT) break;
        if (state.core.phase == ASYNC_RUNNING && !async_poll_once(&state.core)) {""")
    runtime.write_text(source, newline="\n", encoding="ascii")


def run_hosted(folder, *defines):
    exe = folder / "test_continuation"
    source = folder / "test_continuation.c"
    shutil.copyfile(HERE / source.name, source)
    args = ["-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
            "-DTIMER3_MIN_EVENT_GAP=4096", "-DPROGRESS_SAMPLE_INTERVAL=16", *defines]
    paths = [source, folder / "async_core.c"]
    if shutil.which("gcc"):
        command = ["gcc", *args, *map(str, paths), "-o", str(exe)]
        run = [str(exe)]
    else:
        def wslpath(path):
            return subprocess.check_output(["wsl", "--exec", "wslpath", "-u", str(path)],
                                           text=True).strip()

        target = wslpath(exe)
        command = ["wsl", "--exec", "gcc", *args, *map(wslpath, paths), "-o", target]
        run = ["wsl", "--exec", target]
    subprocess.run(command, check=True)
    return subprocess.check_output(run, text=True)


def run_qemu(folder, gcc):
    elf = folder / "qemu-model.elf"
    subprocess.run([str(gcc), "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-march=rv32i_zicsr", "-mabi=ilp32", "-mno-relax", "-ffreestanding",
                    "-fno-builtin", "-fno-jump-tables", "-nostdlib", "-static",
                    "-Wl,-e,_start,--no-relax,--build-id=none", "-DRV32_QEMU",
                    "-DTIMER3_MIN_EVENT_GAP=4096", "-DPROGRESS_SAMPLE_INTERVAL=16",
                    str(folder / "test_continuation.c"), str(folder / "async_core.c"),
                    "-o", str(elf)], check=True)
    path = subprocess.check_output(["wsl", "--exec", "wslpath", "-u", str(elf)],
                                   text=True).strip()
    result = subprocess.run(["wsl", "--exec", "qemu-riscv32", path], check=False, timeout=15)
    if result.returncode:
        raise ValueError(f"QEMU mock assertion failed (source line mod 254 + 1): {result.returncode}")


def read_pinned(path, digest):
    content = path.read_bytes()
    if sha256(content).hexdigest() != digest:
        raise ValueError(f"External input SHA-256 mismatch: {path}")
    return content


def load_inputs(baseline, workspace):
    baseline_files = {Path(path).name: read_pinned(baseline / path, digest)
                      for path, digest in EXPECTED["baseline_inputs"].items()}
    workspace_files = {Path(path).name: read_pinned(workspace / path, digest)
                       for path, digest in EXPECTED["workspace_inputs"].items()}
    frozen = baseline_files.pop(HOUR_V8)
    loader = workspace_files.pop("Mini-G22-Loader.bin")
    return baseline_files | workspace_files, frozen, loader


def word_crc(data):
    """Clock little-endian image words MSB first, with no final complement."""
    remainder = 0xffffffff
    for (word,) in struct.iter_unpack("<I", data):
        for bit in range(31, -1, -1):
            feedback = (remainder >> 31) ^ ((word >> bit) & 1)
            remainder = ((remainder << 1) & 0xffffffff) ^ (0x04c11db7 if feedback else 0)
    return f"{remainder:08x}"


def command(*args):
    return subprocess.check_output([str(arg) for arg in args], stderr=subprocess.STDOUT,
                                   text=True, timeout=30)


def rv_tool(tool_dir, name):
    return tool_dir / ("riscv32-esp-elf-" + name + (".exe" if os.name == "nt" else ""))


def build_one(folder, inputs, tool_dir):
    sources, frozen, loader = inputs
    stage = folder / "source"
    stage.mkdir()
    materialize(stage, sources)
    entry_path = stage / "async_entry_injected.S"
    anchor = "    jal   ra, seam_layout_entry_c"
    entry = replace((stage / "async_entry.S").read_text(encoding="ascii"), anchor,
                    TABLE_INIT.decode("ascii") + anchor)
    entry_path.write_text(entry, encoding="ascii", newline="\n")
    gcc = rv_tool(tool_dir, "gcc")
    names = ("async_runtime.c", "async_core.c", "runtime.c", "asic.c",
             "continuous_init_support.c", entry_path.name, "d_runtime_v2_endpoint.S")
    objects = []
    for name in names:
        source = stage / name
        output = folder / (source.stem + ".o")
        command(gcc, *FLAGS, "-fno-jump-tables", "-I", stage, "-c", source, "-o", output)
        objects.append(output)
    elf = folder / (STEM + ".elf")
    command(gcc, *FLAGS, "-nostdlib", "-static", "-T", stage / "async.ld",
            "-Wl,--gc-sections,--no-relax,--build-id=none", *objects, "-o", elf)
    text_path = folder / "tail.bin"
    command(rv_tool(tool_dir, "objcopy"), "-O", "binary", "-j", ".text", elf, text_path)
    tail = text_path.read_bytes()
    symbols = {words[2]: int(words[0], 16)
               for row in command(rv_tool(tool_dir, "nm"), "-n", elf).splitlines()
               if len(words := row.split()) == 3}
    entry, end = symbols["e_init_entry"], symbols["work_code_end"]
    if (entry != 0x17e10 or entry + len(tail) != end or end != int(EXPECTED["app_code_end"], 16) or
        symbols["async_session_end"] != int(EXPECTED["session_end"], 16) or
        symbols["d_runtime_endpoint"] != end - 12 or
        tail[-12:] != struct.pack("<III", 0x5b960537, 0xcd350513, 0x00008067)):
        raise ValueError("Linked entry, endpoint or RAM layout changed")
    image = frozen[:entry - 0x3000] + tail
    segments = (image[0xd000:], image[:0xde4], loader[:0xec4], loader[0x1e000:0x1f73c])
    crcs = [word_crc(segment) for segment in segments]
    if crcs != EXPECTED["crc_quartet"]:
        raise ValueError(f"CRC quartet drift: {crcs}")
    related = command(rv_tool(tool_dir, "objdump"), "-d", elf).splitlines()
    related[1] = STEM + ".elf:     file format elf32-littleriscv"
    outputs = {
        STEM + ".bin": image,
        STEM + ".elf": elf.read_bytes(),
        STEM + ".txt": f"0x00010000\n0x{end:08x}\n0x00003000\n0x00003de4\n".encode(),
        STEM + ".disasm.txt": ("\n".join(related) + "\n").encode(),
    }
    return outputs, stage


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", required=True, type=Path, help="external evidence workspace")
    parser.add_argument("--baseline", type=Path, help="external frozen hour-v8 source/image directory")
    parser.add_argument("--output", type=Path, help="new directory outside the repo; default ephemeral")
    parser.add_argument("--rv-tools", type=Path, default=Path(os.environ.get("G1_RISCV_TOOL_BIN", DEFAULT_TOOL_DIR)),
                        help="tool directory containing the pinned-build Espressif RV32 executables")
    options = parser.parse_args()
    workspace = options.workspace.resolve()
    baseline = options.baseline or workspace / "outputs/custom-pipeline-overnight/mcu/async_timer3_hour_v8"
    inputs = load_inputs(baseline, workspace)
    with tempfile.TemporaryDirectory(prefix="g1-continue-after-ack-") as first, \
         tempfile.TemporaryDirectory(prefix="g1-continue-after-ack-") as second:
        outputs, stage = build_one(Path(first), inputs, options.rv_tools)
        rebuilt, _ = build_one(Path(second), inputs, options.rv_tools)
        if outputs != rebuilt:
            raise ValueError(f"Nondeterministic output: {[k for k in outputs if outputs[k] != rebuilt[k]]}")
        print(run_hosted(stage).strip())
        baseline = Path(second) / "baseline"
        baseline.mkdir()
        for name in ("async_core.c", "async_core.h", "async_runtime.c"):
            (baseline / name).write_bytes(inputs[0][name])
        old_trace = run_hosted(baseline, "-DTRACE_FIRST", "-DTRACE_BASELINE")
        new_trace = run_hosted(stage, "-DTRACE_FIRST")
        if old_trace != new_trace:
            raise ValueError("First-work MMIO or UART trace differs from frozen hour-v8")
        outputs["FIRST_WORK_ASIC_UART_TRACE.txt"] = new_trace.encode("ascii")
        print(f"PASS {len(new_trace.splitlines())} exact ordered ASIC/UART transactions through first ACK")
        run_qemu(stage, rv_tool(options.rv_tools, "gcc"))
        print("PASS RV32I QEMU hosted replay of the continuation and fault cases")
    hashes = {name: sha256(content).hexdigest() for name, content in outputs.items()}
    if hashes != EXPECTED["artifact_sha256"]:
        changed = sorted(name for name in hashes if hashes[name] != EXPECTED["artifact_sha256"].get(name))
        raise ValueError(f"Held artifact drift: {changed}")
    if options.output:
        directory = options.output.resolve()
        if directory.is_relative_to(HERE.parents[1]):
            raise ValueError("Output must be outside the source checkout")
        directory.mkdir()
        for name, content in outputs.items():
            (directory / name).write_bytes(content)
        (directory / "SHA256SUMS").write_text(
            "".join(f"{value}  {name}\n" for name, value in sorted(hashes.items())),
            encoding="ascii", newline="\n")
    print(f"PASS exact held application SHA-256 {hashes[STEM + '.bin']}")
    print(f"CRC quartet {'/'.join(EXPECTED['crc_quartet'])}")


if __name__ == "__main__":
    main()
