"""Rebuild the held hour-v8 candidate with exactly three callback retargets."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import runpy
import struct
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCE = ROOT / "experimental/g22-bootstrap"
HOUR_SHA = "1941ad3ff204b35d065d8fb2c1aba6135dd9185d5b675d60d8158a2c0327b972"
STOCK_LOADER_SHA = "edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1"
BOOT = runpy.run_path(str(SOURCE / "build.py"))
DATA_BASE, CODE_BASE, APP_END = 0x3000, 0x10000, 0x1983c
CALLS = {
    0x17ed4: ("g1_set_clock_control_words", 0x00078067, (0x17ecc, 0x17ed0), 0x16070, 0),
    0x18384: ("g1_sample_sensor1_bcd", 0x000780e7, (0x18378, 0x1837c), 0x16674, 1),
    0x18418: ("g1_sample_sensor0_bcd", 0x000780e7, (0x183ec, 0x183f8), 0x164c4, 1),
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return sha256(data).hexdigest()


def pinned(path, wanted):
    data = path.read_bytes()
    require(digest(data) == wanted, f"pinned input changed: {path.name}")
    return data


def run(args, cwd):
    result = subprocess.run(args, cwd=cwd, capture_output=True, text=True, timeout=20)
    require(result.returncode == 0, result.stderr)
    return result.stdout


def stock_call_target(image, pair):
    hi, lo = (struct.unpack_from("<I", image, address - DATA_BASE)[0] for address in pair)
    require(hi & 0xfff == 0x7b7 and lo & 0xfffff == 0x78793, "stock a5 target shape changed")
    return (hi & 0xfffff000) + ((lo >> 20) ^ 0x800) - 0x800


def jal(pc, destination, link):
    offset = destination - pc
    require(-(1 << 20) <= offset < (1 << 20) and offset % 4 == 0, "callback JAL out of range")
    return (((offset >> 20) & 1) << 31 | ((offset >> 1) & 0x3ff) << 21 |
            ((offset >> 11) & 1) << 20 | ((offset >> 12) & 0xff) << 12 | link << 7 | 0x6f)


def decode_call(word, pc):
    offset = ((word >> 31) << 20) | (word & 0xff000) | ((word >> 9) & 0x800) | ((word >> 20) & 0x7fe)
    return pc + (offset ^ 0x100000) - 0x100000, (word >> 7) & 31


def compile_callbacks(work):
    flags = BOOT["FLAGS"]
    tool = BOOT["tool"]
    paths = [SOURCE / "src" / name for name in ("calibration.c", "app_softfloat.c", "runtime.c")]
    objects = []
    source_manifest = dict((name, sha) for sha, name in (line.split("  ", 1) for line in
                           (SOURCE / "SOURCE_SHA256SUMS").read_text().splitlines()))
    for path in paths:
        wanted = source_manifest[path.relative_to(SOURCE).as_posix()]
        require(digest(path.read_bytes().replace(b"\r\n", b"\n")) == wanted, f"project callback source changed: {path.name}")
    for path in (*paths, HERE / "callback_io.c"):
        name = path.with_suffix(".o").name
        run([tool("gcc"), *flags, "-fno-jump-tables", "-fstack-usage", "-I", str(SOURCE / "src"),
             "-c", str(path), "-o", name], work)
        objects.append(name)
    options = [f"-Wl,--undefined={item[0]}" for item in CALLS.values()]
    run([tool("gcc"), *flags, "-nostdlib", "-static", *options, "-T", str(HERE / "callbacks.ld"),
         "-Wl,--gc-sections,--no-relax,--build-id=none,-Map=callbacks.map", *objects, "-lgcc", "-o", "callbacks.elf"], work)
    require(not run([tool("nm"), "-u", "callbacks.elf"], work).strip(), "unresolved callbacks")
    run([tool("objcopy"), "-O", "binary", "--only-section=.text", "callbacks.elf", "callbacks.code"], work)
    disasm = run([tool("objdump"), "-d", "callbacks.elf"], work)
    (work / "callbacks.disasm.txt").write_bytes(disasm.encode("ascii"))
    symbols = {name: int(address, 16) for address, name in re.findall(r"^([0-9a-f]+) [tT] (\w+)$",
               run([tool("nm"), "-n", "callbacks.elf"], work), flags=re.M)}
    return (work / "callbacks.code").read_bytes(), symbols


def build(work, baseline_path, stock_loader_path):
    old = pinned(baseline_path, HOUR_SHA)
    require(len(old) == APP_END - DATA_BASE, "frozen hour payload length differs")
    callbacks, symbols = compile_callbacks(work)
    require(callbacks and not len(callbacks) % 4, "unexpected callback section extent")
    image = bytearray(old)
    patches = []
    for pc, (name, word, constants, stock, link) in CALLS.items():
        at = pc - DATA_BASE
        require(struct.unpack_from("<I", old, at)[0] == word and stock_call_target(old, constants) == stock,
                f"hour-v8 call site differs at {pc:#x}")
        destination = symbols[name]
        require(APP_END <= destination < APP_END + len(callbacks), "callback outside appended code")
        patch = jal(pc, destination, link)
        require(decode_call(patch, pc) == (destination, link), "patched link or target differs")
        struct.pack_into("<I", image, at, patch)
        patches.append({"pc": hex(pc), "old_word": f"{word:08x}", "new_word": f"{patch:08x}",
                        "old_target": hex(stock), "new_target": hex(destination), "source": name, "rd": link})
    byte_deltas = [i + DATA_BASE for i, (a, b) in enumerate(zip(old, image)) if a != b]
    require({address & ~3 for address in byte_deltas} == set(CALLS), "binary changed outside three slots")
    image.extend(callbacks)
    end = DATA_BASE + len(image)
    sidecar = f"0x00010000\n0x{end:08x}\n0x00003000\n0x00003de4\n"
    loader = pinned(stock_loader_path, STOCK_LOADER_SHA)
    crc = BOOT["crc_loaded_words"]
    quad = [crc(span) for span in (image[0xd000:], image[:0xde4], loader[:0xec4], loader[0x1e000:0x1e73c])]
    require(quad[1:] == [0x2ec733c1, 0x5f3eb671, 0xfe5b9c7a], "stock data/loader tuple changed")
    payload = bytes(image)
    test = runpy.run_path(str(HERE / "replay.py"))["compare"]
    lifecycle = runpy.run_path(str(HERE / "lifecycle.py"))["compare"](old, payload)
    report = {"offline_only": True, "baseline_app_sha256": HOUR_SHA, "candidate_app_sha256": digest(image),
              "app_code_end": hex(end), "appended_callbacks_bytes": len(callbacks),
              "crc_quartet": [f"{word:08x}" for word in quad], "patches": patches,
              "changed_existing_byte_addresses": [hex(address) for address in byte_deltas],
              "exact_binary_model": test(old, payload, symbols)}
    return {**{name: (work / name).read_bytes() for name in
               ("callbacks.elf", "callbacks.code", "callbacks.map", "callbacks.disasm.txt")},
            "Mini-G22.bin": payload, "Mini-G22.txt": sidecar.encode("ascii"),
            "LIFECYCLE.json": (json.dumps(lifecycle, indent=2) + "\n").encode("ascii"),
            "validation.json": (json.dumps(report, indent=2) + "\n").encode("ascii")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", required=True, type=Path, help="exact externally provided hour-v8 app image")
    parser.add_argument("--stock-loader", required=True, type=Path, help="exact externally provided stock loader")
    parser.add_argument("--output", type=Path, help="optional new directory outside the source checkout")
    args = parser.parse_args()
    out = args.output.resolve() if args.output else None
    require(not out or not out.is_relative_to(ROOT), "place binary outputs outside the source checkout")
    for line in (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii").splitlines():
        sha, name = line.split("  ", 1)
        data = (HERE / name).read_bytes().replace(b"\r\n", b"\n")
        require(digest(data) == sha, f"profile source mismatch: {name}")
    with TemporaryDirectory(prefix="g22-hour-callbacks-") as scratch:
        outputs = build(Path(scratch), args.baseline, args.stock_loader)
        expected = json.loads((HERE / "expected.json").read_text(encoding="ascii"))
        for name, wanted in expected.items():
            require(digest(outputs[name]) == wanted, f"held artifact differs: {name}")
        if out:
            out.mkdir()
            outputs["SHA256SUMS"] = "".join(f"{digest(data)}  {name}\n" for name, data in
                                            sorted(outputs.items())).encode("ascii")
            for name, data in outputs.items():
                with (out / name).open("xb") as handle:
                    handle.write(data)
    print(outputs["validation.json"].decode("ascii"), end="")


if __name__ == "__main__":
    main()
