"""Build the held source-owned loader setup contingency without hardware access."""

import argparse
import difflib
import json
import os
from pathlib import Path
import re
import runpy
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
from hashlib import sha256

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[1]
FIRST = HERE.parent / "g22-source-staged/first_staged"
BOOT = runpy.run_path(str(HERE.parent / "g22-bootstrap/build.py"))
BASE_HOST = REPO / "experimental/fixtures/custom-mcu-loader-v1.2.1.c"
sys.path.insert(0, str(FIRST))
from model import cpu

MARKER, SLOT = 0x84de2b69, 0x4f000208
START, CODE_BYTES, DATA_BYTES = 0x1000, 0xec4, 0x73c
NAMED_READBACK = ("early_read", "clock_write", "control_write", "controller_write", "target_write", "witness_store")
RELEASE = "trace write 400000a0 00001fff"
PREFIX = ["wsl", "-e"] if os.name == "nt" else []


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return sha256(data).hexdigest()


def pinned(path, expected):
    data = path.read_bytes()
    require(digest(data) == expected, f"pinned input changed: {path.name}")
    return data


def linux(path):
    return f"/mnt/{path.drive[0].lower()}/{path.as_posix()[3:]}" if os.name == "nt" else str(path)


def run(arguments, cwd=HERE):
    result = subprocess.run(arguments, cwd=cwd, capture_output=True, text=True, timeout=45)
    require(result.returncode == 0, result.stderr)
    return result.stdout


def change(text, old, new):
    require(text.count(old) == 1, f"native source edit boundary differs: {old!r}")
    return text.replace(old, new)


def compile_setup(work):
    tool, flags, command = BOOT["tool"], BOOT["FLAGS"], run
    command([tool("gcc"), *flags, "-c", str(HERE / "setup.S"), "-o", "setup.o"], work)
    command([tool("gcc"), *flags, "-nostdlib", "-static", "-Wl,--defsym=IMAGE_ENTRY=0x1000",
             "-Wl,--gc-sections,--no-relax,--build-id=none,-Map=setup.map", "-T",
             str(FIRST / "entry.ld"), "setup.o", "-o", "setup.elf"], work)
    command([tool("objcopy"), "-O", "binary", "--only-section=.text", "setup.elf", "setup.code"], work)
    disassembly = command([tool("objdump"), "-d", "setup.elf"], work)
    (work / "setup.disasm.txt").write_bytes(disassembly.encode("ascii"))
    symbols = {name: int(pc, 16) for pc, name in re.findall(r"^([0-9a-f]+) [tT] (\w+)$",
               command([tool("nm"), "-n", "setup.elf"], work), flags=re.M)}
    code = (work / "setup.code").read_bytes()
    require(code[:4] == bytes.fromhex("6f004001") and code[4:0x14] == bytes(16) and len(code) < CODE_BYTES,
            "source entry word or matched code span differs")
    return code, symbols


def replay(code, symbols):
    setups = {}
    for initial in (0x8413, 0x12345660):
        for scenario in ("complete", "blocked-loader-clock", "visible-witness-store-interrupted"):
            machine = cpu.Machine(SimpleNamespace(data=b"", code=code, loader_code=code, symbols={}))
            machine.pc = START
            machine.r[2] = 0x6dc0
            csrs = machine.csrs.copy()
            events, delays = [], []
            park = False

            def read(address, width):
                require(address == 0x40000080 and width == 4, "source control issued an unexpected load")
                events.append(("read", address, initial))
                return initial

            def write(address, width, value):
                require(width == 4, "source control issued a nonword store")
                if scenario == "blocked-loader-clock" and address == 0x40000110:
                    raise cpu.FixtureInterrupted()
                events.append(("write", address, value))
                if scenario == "visible-witness-store-interrupted" and address == SLOT:
                    raise cpu.FixtureInterrupted()

            full = [
                ("read", 0x40000080, initial), ("write", 0x40000080, initial & ~0x10),
                ("write", 0x4000010c, 0x10001), ("write", 0x40000110, 0x33000000),
                ("write", 0x40000114, 0xc8), ("write", 0x4000010c, 0x10000),
                ("write", 0x40000080, 0x64313), ("write", 0x40000014, 0xa38ab),
                ("write", 0x4f00000c, 0xf00), ("write", 0x4f000010, 0x80007e),
                ("write", 0x4f000014, 0), ("write", SLOT, MARKER),
            ]
            machine.read, machine.write = read, write
            base = cpu.APP_START
            cpu.APP_START = START
            iterations = 0
            delay_started_at = None
            try:
                while machine.step_count < 300000:
                    pc = machine.pc
                    if pc == symbols["delay_iteration"]:
                        if machine.r[7] == 10_000:
                            delay_started_at = machine.step_count
                        iterations += 1
                    if pc == symbols["delay_iteration"] + 36:
                        delays.append((iterations, machine.step_count - delay_started_at))
                        iterations = 0
                    machine.step()
                    if machine.pc == pc:
                        require(pc == symbols["park"], "unexpected loop")
                        park = True
                        break
                else:
                    raise ValueError("instruction replay exhausted")
            except cpu.FixtureInterrupted:
                require(scenario != "complete", "unexpected transaction interruption")
            finally:
                cpu.APP_START = base

            expected_delays = [(10000, 90000)] * (1 if scenario == "blocked-loader-clock" else 3)
            require(delays == expected_delays, f"delay iterations changed: {delays}")
            require(events == (full[:3] if scenario == "blocked-loader-clock" else full), "stock-derived MMIO order differs")
            require(machine.csrs == csrs and machine.r[2] == 0x6dc0 and park == (scenario == "complete"),
                    "park, original CSR state or stack differs")
            setups[f"{initial:08x}-{scenario}"] = {
                "events": [[op, f"0x{address:08x}", f"0x{value:08x}"] for op, address, value in events],
                "delay_iteration_counts": [count for count, _ in delays], "park_modeled": park,
                "steps": machine.step_count, "witness_visible_in_model": any(address == SLOT for _, address, _ in events),
            }
    return setups


def candidate_host(source, checksums, words):
    rows = ",\n".join(f"    {{0x{address:04x}U, 0x{word:08x}U}}" for address, word in words)
    helper = change((HERE / "readback.c.in").read_text(), "@CHECKS@", rows)
    anchor = "static int mcu_write(struct mcu *m"
    source = change(source, anchor, helper + "\n" + anchor)
    old = r'''  if (mcu_read(m, 0x1000U, &v) == 0) printf("loader[0x1000]=0x%08x\n", v);
  if (mcu_read(m, 0x1f000U, &v) == 0) printf("loader[0x1f000]=0x%08x\n", v);

'''
    new = r'''  if (mcu_read(m, 0x1000U, &v) < 0 || v != 0x0140006fU) {
    set_failure("matched-setup-anchor reg=0x00001000");
    return -1;
  }
  printf("loader[0x1000]=0x%08x\n", v);
  if (mcu_read(m, 0x1f000U, &v) < 0 || v != 0xd6682b17U) {
    set_failure("matched-setup-anchor reg=0x0001f000");
    return -1;
  }
  printf("loader[0x1f000]=0x%08x\n", v);

  if (verify_matched_setup(m) < 0) return -1;
'''
    source = change(source, old, new)
    anchor = '  snprintf(app_bin, sizeof(app_bin), "%s/Mini-G22.bin", fwdir);'
    profile = r'''  if (bus_override != 0 || !do_load || !force_load || no_reset || app_mode_load ||
      reset_delay_ms != 200 || probe_window_ms != 0 || entry_retry_ms != 0 ||
      !reopen_after_reset || !stock_write_compat || skip_gpio_prep || !verbose) {
    fputs("matched-setup host control requires the pinned bus-0 forced-load profile\n", stderr);
    return 2;
  }

'''
    source = change(source, anchor, profile + anchor)
    anchor = r'''  printf("expected app_code=0x%08x app_data=0x%08x loader_code=0x%08x loader_data=0x%08x\n",'''
    image_gate = r'''  if (app.code_crc != 0xadd386f2U || app.data_crc != 0x8498c803U ||
      loader.code_crc != @CODE_CRC@ || loader.data_crc != @DATA_CRC@ ||
      app.map.code_start != 0x10000U || app.map.code_end != 0x1003cU ||
      app.map.data_start != 0x3000U || app.map.data_end != 0x3004U ||
      loader.map.code_start != 0x1000U || loader.map.code_end != 0x1ec4U ||
      loader.map.data_start != 0x1f000U || loader.map.data_end != 0x1f73cU ||
      app.len != 0xd03cU || loader.len != 0x1e73cU) {
    fputs("matched-setup control image CRCs, spans or lengths differ\n", stderr);
    goto out;
  }
'''
    image_gate = image_gate.replace("@CODE_CRC@", f"0x{checksums[0]:08x}U").replace(
        "@DATA_CRC@", f"0x{checksums[1]:08x}U")
    return change(source, anchor, image_gate + anchor)


def native_fixtures(work, baseline, source, words):
    (work / "test_native.c").write_bytes((HERE / "test_native.c").read_bytes())
    paths = [linux(work / name) for name in
             ("Mini-G22.bin", "Mini-G22.txt", "Mini-G22-Loader.bin", "Mini-G22-Loader.txt")]
    traces = {}
    for label, text, cases in (("reference", baseline, ("normal",)),
                                ("control", source, ("normal", "mismatch", "read-error", "anchor-mismatch"))):
        (work / "host_under_test.c").write_bytes(text.encode("ascii"))
        binary = linux(work / f"mock-{label}")
        run([*PREFIX, "cc", "-O2", linux(work / "test_native.c"), "-o", binary])
        for case in cases:
            commands = run([*PREFIX, binary, case, *paths])
            key = label if label == "reference" else case
            traces[key] = [line for line in commands.splitlines() if line.startswith("trace ")]
    reference = traces["reference"]
    release = reference.index(RELEASE)
    normal = traces["normal"]
    gates = [event for address, word in words for event in
             (f"trace pointer {address:08x}", f"trace read {address:08x} {word:08x}")]
    require(len(reference) == 1450 and len(normal) == 1462 and normal == reference[:release] + gates + reference[release:],
            "native setup host differs from the pinned baseline outside the six reads")
    require(normal[release + len(gates) + 1] == "trace sleep 4", "release wait differs")
    fail_at = words[2][0]
    require(traces["mismatch"] == normal[:release] + gates[:5] +
            [f"trace read {fail_at:08x} {words[2][1] ^ 1:08x}"], "mismatch did not stop before release")
    require(traces["read-error"] == normal[:release] + gates[:4] +
            [f"trace pointer {fail_at:08x}", f"trace read-error {fail_at:08x}", "trace retry-sleep 1ms"] * 3,
            "read failure did not stop before release")
    anchor = normal.index("trace pointer 00001000")
    require(traces["anchor-mismatch"] == normal[:anchor + 1] + ["trace read 00001000 0140006e"],
            "jump anchor failure did not stop before release")
    return {"baseline_events": len(reference), "events": len(normal), "payload_writes": 1424,
            "selected_readback_pairs": gates,
            "release_attempts": {"matched": 1, "mismatch": 0, "read-failed": 0, "anchor-mismatch": 0},
            "postrelease_wait_seconds": 4}


def build(work, stock_loader, app, arm_prefix):
    original = pinned(stock_loader, "edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1")
    stock_sites = {
        0x13ba: 0x0007a703, 0x13c2: 0x00e7a023, 0x13da: 0xe5fff0ef, 0x13ee: 0x00e7a023,
        0x13fe: 0x00d72023, 0x140e: 0x00d72023, 0x1416: 0x00e7a023, 0x1422: 0xe17ff0ef,
        0x1432: 0x00f72023, 0x143a: 0xdffff0ef, 0x144e: 0x00e7a023, 0x1462: 0x00e7a023,
        0x146a: 0x06e000ef, 0x14ec: 0x00e7a023, 0x14f8: 0x0007a023, 0x14be: 0x00e7a023,
    }
    require(all(struct.unpack_from("<I", original, address - START)[0] == expected
                for address, expected in stock_sites.items()), "stock-derived instruction references differ")
    code, symbols = compile_setup(work)
    words = [(symbols[name], struct.unpack_from("<I", code, symbols[name] - START)[0]) for name in NAMED_READBACK]
    require(list(words) == sorted(words) and len({address for address, _ in words}) == 6, "readback order differs")
    data = struct.pack("<I", 0xd6682b17).ljust(DATA_BYTES, b"\0")
    files = {
        "Mini-G22.bin": pinned(app, "99aede8afe7a91d207309f03552a252efe16f6039fcb939ee170387a0d547288"),
        "Mini-G22.txt": b"0x00010000\n0x0001003c\n0x00003000\n0x00003004\n",
        "Mini-G22-Loader.txt": b"0x00001000\n0x0000000000001ec4\n0x0001F000\n0x000000000001f73c\n",
    }
    files["Mini-G22-Loader.bin"] = code.ljust(0x1e000, b"\0") + data
    for name, value in files.items():
        (work / name).write_bytes(value)
    crc = BOOT["crc_loaded_words"]
    code_crc, data_crc = crc(code.ljust(CODE_BYTES, b"\0")), crc(data)
    quad = (crc(files["Mini-G22.bin"][0xd000:]), crc(files["Mini-G22.bin"][:4]), code_crc, data_crc)
    require(quad[:2] == (0xadd386f2, 0x8498c803) and data_crc == 0x822d54da and
            MARKER not in {*quad, 0xdeadbeef, 0x7394e265, 0x72d18b64, 0x5f3eb671}, "held CRC constraints differ")
    previous = pinned(BASE_HOST, "19f4163f38e47394954518aec10088d13dfd7b6d6b32d5539a8a2da3db827d91").decode("ascii")
    host = candidate_host(previous, (code_crc, data_crc), words)
    src = work / "matched-setup-host-loader-v1.c"
    src.write_bytes(host.encode("ascii"))
    arm = work / "matched-setup-host-loader-v1.arm"
    run([*PREFIX, arm_prefix + "gcc", "-O2", "-static", "-fno-ident", "-Wl,--build-id=none", "-s", "-mcpu=cortex-a7",
         "-marm", "-mfloat-abi=hard", linux(src), "-o", linux(arm)])
    binary = arm.read_bytes()
    require(binary[:7] == b"\x7fELF\x01\x01\x01" and binary[18:20] == b"\x28\x00", "candidate ARM ELF differs")
    artifacts = {name: (work / name).read_bytes() for name in (
        "setup.elf", "setup.code", "setup.disasm.txt", "setup.map", src.name, arm.name)}
    patch = difflib.unified_diff(previous.splitlines(keepends=True), host.splitlines(keepends=True),
                                 fromfile="native/custom-mcu-loader.c", tofile=src.name)
    report = {"offline_only": True, "crc_quartet": [f"{value:08x}" for value in quad],
              "meaningful_code_bytes": len(code), "witness": f"0x{MARKER:08x}", "park": hex(symbols["park"]),
              "readback": [{"symbol": name, "address": hex(address), "word": f"{word:08x}"}
                           for name, (address, word) in zip(NAMED_READBACK, words)],
              "model": replay(code, symbols), "native_mock": native_fixtures(work, previous, host, words)}
    return {**files, **artifacts, "HOST_SOURCE.diff": "".join(patch).encode("ascii"),
            "validation.json": (json.dumps(report, indent=2) + "\n").encode("ascii")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stock-loader", required=True, type=Path, help="external stock loader for instruction checks")
    parser.add_argument("--app", required=True, type=Path, help="external pinned first-staged app")
    parser.add_argument("--arm-prefix", default=os.environ.get("G1_ARM_PREFIX", "arm-none-linux-gnueabihf-"),
                        help="ARM compiler prefix, as seen from WSL on Windows")
    parser.add_argument("--output", type=Path, help="optional new directory outside the checkout")
    args = parser.parse_args()
    output = args.output.resolve() if args.output else None
    require(not output or not output.is_relative_to(REPO), "place generated binaries outside the checkout")
    for line in (HERE / "SOURCE_SHA256SUMS").read_text().splitlines():
        wanted, name = line.split("  ", 1)
        data = (HERE / name).read_bytes().replace(b"\r\n", b"\n")
        require(digest(data) == wanted, f"source manifest differs: {name}")
    with TemporaryDirectory(prefix="g22-matched-loader-setup-") as temp:
        result = build(Path(temp), args.stock_loader, args.app, args.arm_prefix)
        for name, wanted in json.loads((HERE / "expected.json").read_text()).items():
            require(digest(result[name]) == wanted, f"held artifact differs: {name}")
        if output:
            output.mkdir()
            result["SHA256SUMS"] = "".join(f"{digest(content)}  {name}\n"
                                          for name, content in sorted(result.items())).encode()
            for name, content in result.items():
                with (output / name).open("xb") as file:
                    file.write(content)
    report = json.loads(result["validation.json"])
    print(json.dumps({name: value for name, value in report.items() if name != "model"}, indent=2))


if __name__ == "__main__":
    main()
