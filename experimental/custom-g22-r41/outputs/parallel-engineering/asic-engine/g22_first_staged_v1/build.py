"""Build and verify a held source-only loader-to-app probe. No device entry points."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
SOURCE = ROOT / "g1m-custom-firmware/experimental/g22-bootstrap"
NATIVE = ROOT / "g1m-custom-firmware/src/miner/native"
FROZEN = ROOT / "outputs/custom-pipeline-overnight/mcu/full_custom_bootstrap/build"
COMMON = runpy.run_path(str(SOURCE / "build.py"))
sys.path.insert(0, str(ROOT / "outputs/g1mini-asic-diagnostic-suite"))
from model import cpu

SLOT = 0x4f000208
G22_COUNT = 0x4f000210
MARKERS = (0x674c1101, 0x674c1102, 0x674c1103, 0x674c1104)
MCU_SETUP = [
    (0x40000080, 0x8403), (0x4000010c, 0x10001), (0x40000110, 0x33000000),
    (0x40000114, 0xc8), (0x4000010c, 0x10000), (0x40000080, 0x64313),
    (0x40000014, 0xa38ab), (0x4f00000c, 0xf00), (0x4f000010, 0x80007e), (0x4f000014, 0),
]
APP_DATA = bytes.fromhex("e219b041")
LOADER_DATA = bytes.fromhex("f944a27c")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def command(arguments, cwd):
    run = subprocess.run(arguments, cwd=cwd, check=True, capture_output=True, text=True, timeout=30)
    return run.stdout


def compile_image(work, name, entry):
    tool = COMMON["tool"]
    flags = COMMON["FLAGS"]
    objects = [f"{name}-entry.o"]
    switches = ["-DBUILD_LOADER"] if name == "loader" else []
    command([tool("gcc"), *flags, *switches, "-c", str(HERE / "entry.S"), "-o", objects[0]], work)
    if name == "loader":
        objects.append("loader-core.o")
        command([tool("gcc"), *flags, "-c", str(HERE / "loader.c"), "-o", objects[-1]], work)
    command([tool("gcc"), *flags, "-nostdlib", "-static", f"-Wl,--defsym=IMAGE_ENTRY={entry:#x}",
             f"-Wl,--gc-sections,--no-relax,--build-id=none,-Map={name}.map", "-T", str(HERE / "entry.ld"),
             *objects, "-o", f"{name}.elf"], work)
    command([tool("objcopy"), "-O", "binary", "--only-section=.text", f"{name}.elf", f"{name}.code"], work)
    disassembly = command([tool("objdump"), "-d", f"{name}.elf"], work)
    (work / f"{name}.disasm.txt").write_bytes(disassembly.encode("ascii"))
    return (work / f"{name}.code").read_bytes()


def native_replay(work, app_name, loader_name):
    def linux(path):
        return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)

    prefix = ["wsl", "-e"] if os.name == "nt" else []
    executable = linux(work / "native_prepare_replay")
    command([*prefix, "cc", "-O2", "-I", linux(NATIVE), linux(HERE / "native_prepare_replay.c"),
             "-o", executable], work)
    original_names = ("source-app-bootstrap-held", "source-loader-unqualified")
    originals = [linux(FROZEN / f"{name}.{extension}") for name in original_names
                 for extension in ("bin", "layout-proposal.txt")]
    packed = [linux(work / f"{name}.{extension}") for name in (app_name, loader_name)
              for extension in ("bin", "txt")]
    return command([*prefix, executable, *originals, *packed], work).strip().split()


class CoreReplay(cpu.Machine):
    def __init__(self, app, loader, case):
        image = SimpleNamespace(data=APP_DATA, code=app, loader_code=loader, symbols={})
        super().__init__(image)
        self.app, self.loader, self.case = app, loader, case
        self.pc = 0x10000 if case == "direct-app" else 0x1000
        self.spans = {0x1000: loader, 0x3000: APP_DATA, 0x10000: app, 0x1f000: LOADER_DATA}
        self.host = dict(zip(range(G22_COUNT, G22_COUNT + 16, 4), (len(app) // 4, 1, len(loader) // 4, 1)))
        self.host[0x40000080] = 0x8413
        if case == "bad-count":
            self.host[G22_COUNT + 12] = 0x1000
        self.stack_words = {}
        self.writes = []
        self.app_entries = []

    def step(self):
        if self.pc == 0x10000:
            self.app_entries.append(self.pc)
            if self.case == "corrupt-token":
                self.r[29] ^= 1
        base = 0x1000 if self.pc < 0x10000 else 0x10000
        self.image.code = self.loader if base == 0x1000 else self.app
        try:
            cpu.APP_START = base
            super().step()
        finally:
            cpu.APP_START = 0x10000

    def read(self, address, width):
        require(width == 4, "unexpected access width")
        for base, data in self.spans.items():
            offset = address - base
            if 0 <= offset <= len(data) - width:
                return int.from_bytes(data[offset:offset + width], "little")
        if address in self.stack_words:
            return self.stack_words[address]
        return self.host[address]

    def write(self, address, width, value):
        require(width == 4, "unexpected access width")
        if 0x1ff00 <= address < 0x1ff50:
            self.stack_words[address] = value
        else:
            self.writes.append((address, value))


def replay_core(app, loader, checksums):
    result = {}
    for case, marker in zip(("complete", "direct-app", "corrupt-token", "bad-count"),
                            (MARKERS[0], MARKERS[1], MARKERS[1], MARKERS[3])):
        machine = CoreReplay(app, loader, case)
        while machine.step_count < 500_000:
            pc = machine.pc
            machine.step()
            if machine.pc == pc:
                break
        else:
            raise ValueError("did not reach park under replay budget")
        expected = [] if case == "direct-app" else list(MCU_SETUP)
        if case in ("complete", "corrupt-token"):
            expected += list(zip(range(0x4f000200, 0x4f000210, 4), checksums)) + [(0x4f000004, 0x10e00)]
        expected += [(SLOT, marker)]
        require(machine.writes == expected, f"unexpected MMIO order for {case}: {machine.writes!r}")
        require(len(machine.app_entries) == (case != "bad-count"), f"unexpected app entry in {case}")
        result[case] = {"park_pc": hex(machine.pc), "instructions": machine.step_count,
                        "witness": f"{marker:08x}", "lowest_stack_store":
                        hex(min(machine.stack_words)) if machine.stack_words else None}
    return result


def build(work):
    app, loader = compile_image(work, "app", 0x10000), compile_image(work, "loader", 0x1000)
    require(app and loader and len(app) % 4 == len(loader) % 4 == 0, "invalid word span")
    require(len(app) <= 0xf000 and len(loader) <= 0x2000, "code span exceeds established memory")
    (work / "Mini-G22.bin").write_bytes(APP_DATA.ljust(0xd000, b"\x00") + app)
    (work / "Mini-G22-Loader.bin").write_bytes(loader.ljust(0x1e000, b"\x00") + LOADER_DATA)
    (work / "Mini-G22.txt").write_bytes(f"0x00010000\n0x{0x10000 + len(app):08x}\n0x00003000\n0x00003004\n".encode())
    (work / "Mini-G22-Loader.txt").write_bytes(f"0x00001000\n0x{0x1000 + len(loader):08x}\n0x0001f000\n0x0001f004\n".encode())
    checksums = [COMMON["crc_loaded_words"](span) for span in (app, APP_DATA, loader, LOADER_DATA)]
    require(not set(MARKERS) & set(checksums + [0x5f3eb671]), "witness collides with CRC")
    native = native_replay(work, "Mini-G22", "Mini-G22-Loader")
    crc_strings = [f"{crc:08x}" for crc in checksums]
    require(native == crc_strings + [str((len(app) + len(loader)) // 4 + 2)], "native preparation differs")
    results = {"offline_only": True, "native_loader_source_sha256": digest((NATIVE / "custom-mcu-loader.c").read_bytes()),
               "raw_proposals_rejected_before_transfer": True, "word_crc_quartet": crc_strings,
               "mock_wire_writes": int(native[-1]), "rv32_replay": replay_core(app, loader, checksums)}
    (work / "validation.json").write_bytes((json.dumps(results, indent=2) + "\n").encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--record", action="store_true", help="write this held candidate's artifacts")
    args = parser.parse_args()
    output = HERE / "build"
    with tempfile.TemporaryDirectory(prefix="g22-first-staged-") as tmp:
        work = Path(tmp)
        build(work)
        files = sorted(path for path in work.iterdir() if path.suffix not in (".o", ".su") and
                       path.name != "native_prepare_replay")
        manifest = "".join(f"{digest(path.read_bytes())}  {path.name}\n" for path in files).encode()
        if args.record:
            output.mkdir(exist_ok=False)
            for path in files:
                (output / path.name).write_bytes(path.read_bytes())
            (output / "SHA256SUMS").write_bytes(manifest)
        else:
            require((output / "SHA256SUMS").read_bytes() == manifest, "rebuild identity differs")
            require(all((output / path.name).read_bytes() == path.read_bytes() for path in files),
                    "retained file differs")
    print((output / "validation.json").read_text(), end="")


if __name__ == "__main__":
    main()
