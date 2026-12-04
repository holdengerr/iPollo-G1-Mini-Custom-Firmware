"""Build and inspect saved G1 long-mode frames. The module has no device I/O."""

import argparse
from binascii import crc_hqx
from dataclasses import asdict, dataclass
from hashlib import sha256
import json
from pathlib import Path
import stat
import struct
from typing import Sequence


SYNC = b"\xff\x55"
WORK_LENGTH = 260
RESULT_LENGTH = 186
PREPOW_LENGTH = 238
PROOF_WORDS = 42
STORE_PC = 0x228AC


def _exact_bytes(value, count: int, field: str) -> bytes:
    if not isinstance(value, bytes) or len(value) != count:
        raise ValueError(f"{field} must be exactly {count} bytes")
    return value


def _bounded_int(value, maximum: int, field: str) -> int:
    if type(value) is not int or not 0 <= value <= maximum:
        raise ValueError(f"{field} must be an integer in [0, {maximum}]")
    return value


def crc16(body: bytes) -> int:
    """Unreflected polynomial 0x1021, seed zero, no final XOR."""
    return crc_hqx(body, 0)


def _build_frame(command: int, node: int, payload: bytes) -> bytes:
    body = bytes((command, _bounded_int(node, 9, "node"))) + payload
    return SYNC + body + crc16(body).to_bytes(2, "big")


def _check_frame(raw: bytes, length: int, command: int) -> None:
    _exact_bytes(raw, length, "frame")
    if raw[:3] != SYNC + bytes((command,)):
        raise ValueError(f"expected ff 55 {command:02x} frame header")
    _bounded_int(raw[3], 9, "node")
    actual = int.from_bytes(raw[-2:], "big")
    if actual != crc16(raw[2:-2]):
        raise ValueError("frame CRC mismatch")


@dataclass(frozen=True)
class WorkFrame:
    raw: bytes
    node: int
    prepow: bytes
    seed: bytes
    trailer: bytes

    @property
    def payload(self) -> bytes:
        return self.raw[4:-2]

    @property
    def sha256(self) -> str:
        return sha256(self.raw).hexdigest()

    @property
    def payload_sha256(self) -> str:
        return sha256(self.payload).hexdigest()


@dataclass(frozen=True)
class ResultFrame:
    raw: bytes
    node: int
    nonce: bytes
    edges: tuple[int, ...]
    telemetry: bytes

    @property
    def payload(self) -> bytes:
        return self.raw[4:-2]

    @property
    def identity_bytes(self) -> bytes:
        """Eight serialized identity bytes followed by all 42 proof words."""
        return self.raw[4:180]

    @property
    def sha256(self) -> str:
        return sha256(self.raw).hexdigest()


@dataclass(frozen=True)
class RegisterWrite:
    address: int
    value: int
    pc: int
    call_pc: int
    frame_offset: int
    width_bytes: int
    source_bytes: int


def lane_seed(seed: bytes, lane: int) -> bytes:
    """Apply the normal long-frame stock host lane transformation."""
    _exact_bytes(seed, 8, "seed")
    if type(lane) is not int or lane not in (1, 2, 3):
        raise ValueError("long-frame lane must be 1, 2 or 3")
    return seed[:2] + bytes(((seed[2] & 0xCF) | (lane << 4), 0)) + seed[4:]


def stock_trailer(difficulty: int) -> bytes:
    """Encode the recovered stock path for a nonnegative uint32 JSON difficulty."""
    return _bounded_int(difficulty, 0xFFFFFFFF, "stock uint32 difficulty").to_bytes(8, "big")


def build_work(prepow: bytes, seed: bytes, trailer: bytes, node: int = 0) -> bytes:
    payload = (_exact_bytes(prepow, PREPOW_LENGTH, "prepow") + _exact_bytes(seed, 8, "seed")
               + _exact_bytes(trailer, 8, "trailer"))
    return _build_frame(0, node, payload)


def build_stock_work(prepow: bytes, seed: bytes, lane: int, difficulty: int) -> bytes:
    return build_work(prepow, lane_seed(seed, lane), stock_trailer(difficulty))


def parse_work(raw: bytes) -> WorkFrame:
    _check_frame(raw, WORK_LENGTH, 0)
    return WorkFrame(raw, raw[3], raw[4:0xF2], raw[0xF2:0xFA], raw[0xFA:0x102])


def build_result(nonce: bytes, edges: Sequence[int], telemetry: bytes, node: int = 0) -> bytes:
    """Encode structure only. A caller must supply provenance and separately verify proof."""
    _exact_bytes(nonce, 8, "nonce")
    _exact_bytes(telemetry, 4, "telemetry")
    if len(edges) != PROOF_WORDS:
        raise ValueError("result must contain exactly 42 proof words")
    words = (_bounded_int(word, 0xFFFFFFFF, "proof word") for word in edges)
    payload = nonce + struct.pack(">42I", *words) + telemetry
    return _build_frame(4, node, payload)


def parse_result(raw: bytes) -> ResultFrame:
    _check_frame(raw, RESULT_LENGTH, 4)
    return ResultFrame(raw, raw[3], raw[4:12], struct.unpack(">42I", raw[12:180]), raw[180:184])


def staging_writes(work: WorkFrame) -> tuple[RegisterWrite, ...]:
    """Return the 64 ordered Mini MMIO32 stores represented by a valid work frame."""
    # Ensure an externally instantiated dataclass still represents a complete valid frame.
    _check_frame(work.raw, WORK_LENGTH, 0)

    def write(address: int, call_pc: int, offset: int, span: int = 4) -> RegisterWrite:
        source = work.raw[offset:offset + span]
        return RegisterWrite(address, int.from_bytes(source, "big"), STORE_PC, call_pc, offset, 4, span)

    metadata = (
        write(0x41000090, 0x2242A, 0xFE), write(0x41000094, 0x22442, 0xFA),
        write(0x41000028, 0x2245A, 0xF6), write(0x4100002C, 0x22472, 0xF2),
    )
    complete = tuple(write(0x410002E8 - 4 * i, 0x224BE, 0x06 + 4 * i) for i in range(59))
    return metadata + complete + (write(0x410002EC, 0x2250A, 0x04, 2),)


def _read_frame(path: Path, size: int) -> bytes:
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("input must be a regular saved file")
    with path.open("rb") as stream:
        return stream.read(size + 1)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    build = commands.add_parser("build-work", help="construct an exact long work frame")
    build.add_argument("--prepow-hex", required=True)
    build.add_argument("--seed-hex", required=True)
    build.add_argument("--lane", type=int, choices=(1, 2, 3))
    build.add_argument("--node", type=int, default=0)
    source = build.add_mutually_exclusive_group(required=True)
    source.add_argument("--trailer-hex")
    source.add_argument("--stock-difficulty", type=int)
    build.add_argument("--out", type=Path, required=True)
    for command in ("inspect-work", "inspect-result"):
        inspect = commands.add_parser(command, help="verify and decode a saved binary frame")
        inspect.add_argument("frame", type=Path)
    options = parser.parse_args()
    try:
        if options.command == "build-work":
            prepow = bytes.fromhex(options.prepow_hex)
            seed = bytes.fromhex(options.seed_hex)
            if options.stock_difficulty is not None:
                if options.lane is None or options.node != 0:
                    raise ValueError("stock construction requires --lane and broadcast node 0")
                frame = build_stock_work(prepow, seed, options.lane, options.stock_difficulty)
            else:
                if options.lane is not None:
                    seed = lane_seed(seed, options.lane)
                frame = build_work(prepow, seed, bytes.fromhex(options.trailer_hex), options.node)
            with options.out.open("xb") as stream:
                stream.write(frame)
            report = {"frame_bytes": len(frame), "frame_sha256": sha256(frame).hexdigest()}
        elif options.command == "inspect-work":
            work = parse_work(_read_frame(options.frame, WORK_LENGTH))
            report = {"frame_sha256": work.sha256, "payload_sha256": work.payload_sha256,
                      "node": work.node, "prepow_hex": work.prepow.hex(), "seed_hex": work.seed.hex(),
                      "trailer_hex": work.trailer.hex(), "crc16": work.raw[-2:].hex(),
                      "asic_stores": [asdict(store) for store in staging_writes(work)]}
        else:
            result = parse_result(_read_frame(options.frame, RESULT_LENGTH))
            report = {"frame_sha256": result.sha256, "identity_sha256": sha256(result.identity_bytes).hexdigest(),
                      "node": result.node, "nonce_hex": result.nonce.hex(), "proof_words": result.edges,
                      "telemetry_hex": result.telemetry.hex(), "crc16": result.raw[-2:].hex()}
        print(json.dumps(report, indent=2))
    except (ValueError, OSError) as error:
        parser.exit(1, f"wire error: {error}\n")


if __name__ == "__main__":
    main()
