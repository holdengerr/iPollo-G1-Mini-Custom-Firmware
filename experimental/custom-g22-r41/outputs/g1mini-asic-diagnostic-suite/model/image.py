"""Verify the exact ELF and flat application bytes before offline execution."""

from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import struct

MASK = 0xFFFFFFFF
APP_START = 0x10000
DATA_START = 0x3000
STACK_START = 0x7000
STACK_TOP = 0x8000
LOADER_START = 0x1000
LOADER_SHA256 = "edfd117fc98657d869a1ef9c44c7657d7677cbc1baa6ec41653179c835a55ab1"
SUITE = Path(__file__).resolve().parents[1]
WORKSPACE = SUITE.parents[1]


def expect(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def crc_reference(data):
    """Loader CRC over little-endian words, with MSB first within each word."""
    expect(len(data) % 4 == 0, "CRC span needs complete words")
    state = MASK
    for base in range(0, len(data), 4):
        for byte in data[base:base + 4][::-1]:
            state ^= byte << 24
            for _ in range(8):
                polynomial = 0x04C11DB7 if state & 0x80000000 else 0
                state = ((state << 1) & MASK) ^ polynomial
    return state


def _mapped_sections(elf):
    expect(elf[:7] == b"\x7fELF\x01\x01\x01", "expected little-endian ELF32")
    expect(struct.unpack_from("<HHI", elf, 16) == (2, 243, 1), "expected RV32 executable")
    entry, program_offset, section_offset = struct.unpack_from("<III", elf, 24)
    program_size, program_count, section_size, section_count = struct.unpack_from("<4H", elf, 42)
    expect(entry == APP_START and program_size == 32 and section_size == 40,
           "unexpected ELF layout")
    loads = {}
    for index in range(program_count):
        offset = program_offset + index * program_size
        kind, file_offset, virt, phys, file_size, memory_size, flags, _ = struct.unpack_from(
            "<8I", elf, offset
        )
        if kind == 1:
            expect(virt == phys and file_size == memory_size and phys not in loads,
                   "ELF load requires unmapped relocation or zeroing")
            loads[phys] = (flags, elf[file_offset:file_offset + file_size])
    sections = [
        struct.unpack_from("<10I", elf, section_offset + index * section_size)
        for index in range(section_count)
    ]
    symbols = {}
    for _, kind, _, _, offset, size, string_index, _, _, entry_size in sections:
        if kind != 2:
            continue
        expect(entry_size == 16 and size % entry_size == 0, "unexpected ELF symbol size")
        string_offset, string_size = sections[string_index][4:6]
        strings = elf[string_offset:string_offset + string_size]
        for pos in range(offset, offset + size, entry_size):
            name_offset, value, _, info, _, section = struct.unpack_from("<IIIBBH", elf, pos)
            if section and name_offset and info >> 4:
                end = strings.index(0, name_offset)
                name = strings[name_offset:end].decode("ascii")
                expect(name not in symbols, f"duplicate exported ELF symbol {name}")
                symbols[name] = value
    return loads, symbols


@dataclass(frozen=True)
class Image:
    metadata: dict
    code: bytes
    data: bytes
    loader_code: bytes
    checksums: dict
    symbols: dict


def load_image(path, workspace=WORKSPACE, source_root=SUITE / "firmware"):
    meta = json.loads((path / "image-metadata.json").read_text(encoding="ascii"))
    manifest = json.loads((path / "build-manifest.json").read_text(encoding="ascii"))
    for name, expected in manifest["artifact_sha256"].items():
        expect(digest((path / name).read_bytes()) == expected, f"artifact identity mismatch {name}")
    inputs = manifest["identity_inputs"]
    identity = json.dumps(inputs, sort_keys=True, separators=(",", ":")).encode("ascii")
    expect(digest(identity) == meta["build_sha256"], "build identity mismatch")
    for name, expected in inputs["source_sha256"].items():
        folder = SUITE / "oracle" if name in ("init_program.h", "work_program.h") else source_root
        expect(digest((folder / name).read_bytes()) == expected, f"source identity mismatch {name}")
    expect(meta["entry"] == APP_START and meta["stack_top"] == STACK_TOP,
           "application entry or stack assumption changed")

    flat = (path / meta["application_file"]).read_bytes()
    expect(digest(flat) == meta["application_sha256"] and len(flat) == meta["application_bytes"],
           "flat application hash or size mismatch")
    mapping = (path / meta["application_map_file"]).read_bytes()
    expect(digest(mapping) == meta["application_map_sha256"], "application sidecar hash mismatch")
    code_start, code_end, data_start, data_end = (int(line, 0) for line in mapping.splitlines())
    padded_offset = code_start - data_start
    expect(code_start == APP_START and data_start == DATA_START, "stock app starts changed")
    expect(0 < code_end - code_start <= 0x7E10 and 0 < data_end - data_start <= 0xDE4,
           "apparent transfer exceeds stock app spans")
    data, gap, code = flat[:data_end - data_start], flat[data_end - data_start:padded_offset], flat[padded_offset:]
    expect(len(code) == code_end - code_start and gap == bytes(len(gap)),
           "application transfer file extent or zero gap mismatch")
    expect(meta["build_sha256"].encode("ascii") + b"\0" in data, "app data lacks build identity")
    elf = (path / (Path(meta["application_file"]).stem + ".elf")).read_bytes()
    expect(digest(elf) == meta["elf_sha256"], "ELF hash mismatch")
    loads, symbols = _mapped_sections(elf)
    expect(loads == {APP_START: (5, code), DATA_START: (6, data)}, "ELF modes or load bytes differ")

    pins = meta.get("pinned_originals", {})
    for role, pin in pins.items():
        raw = (workspace / pin["workspace_path"]).read_bytes()
        expect(len(raw) == pin["bytes"] and digest(raw) == pin["sha256"], f"pinned original mismatch {role}")
    loader = (workspace / "firmware/Mini-G22-Loader.bin").read_bytes()
    expect(digest(loader) == LOADER_SHA256, "original loader hash mismatch")
    loader_map = [int(line, 0) for line in (workspace / "firmware/Mini-G22-Loader.txt").read_bytes().splitlines()]
    expect(loader_map == [LOADER_START, 0x1EC4, 0x1F000, 0x1F73C], "original loader map mismatch")
    loader_code, loader_data = loader[:0xEC4], loader[0x1E000:]

    names = ("app_code", "app_data", "loader_code", "loader_data")
    checksums = dict(zip(names, (crc_reference(raw) for raw in (code, data, loader_code, loader_data))))
    expect(checksums == {key: int(value, 16) for key, value in meta["expected_startup_crc32"].items()},
           "independent startup CRC mismatch")
    return Image(meta, code, data, loader_code, checksums, symbols)
