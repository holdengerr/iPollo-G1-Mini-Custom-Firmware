"""Verify an exact materialized header and 42 natural Cuckatoo edge indices."""

from __future__ import annotations

from dataclasses import asdict, dataclass
from hashlib import blake2b, sha256
from itertools import islice
from pathlib import Path
from struct import unpack
from typing import Iterable
import argparse
import json
import stat


PROOF_SIZE = 42
U64_MASK = (1 << 64) - 1
MAX_HEADER_BYTES = 4096


@dataclass(frozen=True)
class Verification:
    valid: bool
    reason: str
    header_sha256: str
    endpoints: tuple[tuple[int, int], ...] = ()


def materialize_g1_header(prepow: bytes, result_nonce: bytes) -> bytes:
    """Apply the candidate G1 Cuckatoo32 mapping without changing wire bytes."""
    if not isinstance(prepow, bytes) or len(prepow) != 238:
        raise ValueError("the prepow must be exactly 238 bytes")
    if not isinstance(result_nonce, bytes) or len(result_nonce) != 8:
        raise ValueError("the result nonce must be exactly eight bytes")
    return prepow + result_nonce


def derive_keys(header: bytes) -> tuple[int, int, int, int]:
    return unpack("<QQQQ", blake2b(header, digest_size=32).digest())


def rotate(word: int, count: int) -> int:
    return ((word << count) | (word >> (64 - count))) & U64_MASK


def sip_round(a: int, b: int, c: int, d: int) -> tuple[int, int, int, int]:
    a = (a + b) & U64_MASK
    c = (c + d) & U64_MASK
    b = rotate(b, 13) ^ a
    d = rotate(d, 16) ^ c
    a = rotate(a, 32)
    c = (c + b) & U64_MASK
    a = (a + d) & U64_MASK
    b = rotate(b, 17) ^ c
    d = rotate(d, 21) ^ a
    return a, b, rotate(c, 32), d


def siphash24(keys: tuple[int, int, int, int], word: int) -> int:
    """Tromp/Grin four-lane SipHash-2-4 with a single edge-side word."""
    a, b, c, d = keys
    d ^= word
    for _ in range(2):
        a, b, c, d = sip_round(a, b, c, d)
    a ^= word
    c ^= 0xFF
    for _ in range(4):
        a, b, c, d = sip_round(a, b, c, d)
    return a ^ b ^ c ^ d


def cycle_reason(endpoints: tuple[tuple[int, int], ...]) -> str:
    # A contracted node is identified by partition and the upper 31 bits.
    # A legal visit uses both of its opposite-parity endpoint halves.
    incidence: dict[tuple[int, int], list[tuple[int, int]]] = {}
    for index, edge in enumerate(endpoints):
        for side, endpoint in enumerate(edge):
            incidence.setdefault((side, endpoint >> 1), []).append((index, endpoint & 1))

    neighbors: list[list[int]] = [[] for _ in endpoints]
    for ends in incidence.values():
        if len(ends) > 2:
            return "branch"
        if len(ends) != 2 or ends[0][1] == ends[1][1]:
            return "dead_end_or_nonmatching_endpoints"
        (left, _), (right, _) = ends
        neighbors[left].append(right)
        neighbors[right].append(left)

    visited = {0}
    pending = [0]
    while pending:
        for neighbor in neighbors[pending.pop()]:
            if neighbor not in visited:
                visited.add(neighbor)
                pending.append(neighbor)
    return "valid_42_cycle" if len(visited) == len(endpoints) else "disconnected_cycles"


def _verify_cuckatoo(header: bytes, edges: Iterable[int], edge_bits: int) -> Verification:
    if not isinstance(header, bytes) or not 0 < len(header) <= MAX_HEADER_BYTES:
        raise ValueError(f"an exact materialized header must be 1 to {MAX_HEADER_BYTES} bytes")
    fingerprint = sha256(header).hexdigest()
    mask = (1 << edge_bits) - 1
    proof = tuple(islice(edges, PROOF_SIZE + 1))
    if len(proof) != PROOF_SIZE:
        return Verification(False, "wrong_edge_count", fingerprint)
    if any(type(edge) is not int or not 0 <= edge <= mask for edge in proof):
        return Verification(False, "edge_out_of_range_or_type", fingerprint)
    if any(left >= right for left, right in zip(proof, proof[1:])):
        return Verification(False, "edges_not_strictly_ascending", fingerprint)

    keys = derive_keys(header)
    endpoints = tuple((siphash24(keys, 2 * edge) & mask,
                       siphash24(keys, 2 * edge + 1) & mask) for edge in proof)
    reason = cycle_reason(endpoints)
    return Verification(reason == "valid_42_cycle", reason, fingerprint, endpoints)


def verify_cuckatoo31(header: bytes, edges: Iterable[int]) -> Verification:
    return _verify_cuckatoo(header, edges, 31)


def verify_cuckatoo32(header: bytes, edges: Iterable[int]) -> Verification:
    return _verify_cuckatoo(header, edges, 32)


def read_vector(path: Path) -> dict:
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("the vector must be a regular JSON file")
    limit = 65536
    with path.open("rb") as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError("the JSON vector exceeds 64 KiB")
    vector = json.loads(data)
    if not isinstance(vector, dict):
        raise ValueError("the JSON vector must contain an object")
    return vector


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("vector", type=Path, help="JSON with exact header_hex and integer edges")
    parser.add_argument("--edge-bits", type=int, choices=(31, 32), help="override the vector's graph size explicitly")
    parser.add_argument("--endpoints", action="store_true", help="include calculated endpoints in the report")
    args = parser.parse_args()
    try:
        vector = read_vector(args.vector)
        header = bytes.fromhex(vector["header_hex"])
        if not isinstance(vector["edges"], list):
            raise ValueError("edges must be a JSON array")
        edge_bits = args.edge_bits if args.edge_bits is not None else vector.get("edge_bits", 32)
        if type(edge_bits) is not int or edge_bits not in (31, 32):
            raise ValueError("edge_bits must be 31 or 32")
        result = _verify_cuckatoo(header, vector["edges"], edge_bits)
        if "header_sha256" in vector and result.header_sha256 != vector["header_sha256"]:
            raise ValueError("exact header SHA-256 differs from the vector")
    except (OSError, ValueError, TypeError, KeyError) as error:
        parser.exit(2, f"rejected input: {error}\n")
    report = asdict(result)
    report["edge_bits"] = edge_bits
    if not args.endpoints:
        report.pop("endpoints")
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0 if result.valid else 1


if __name__ == "__main__":
    raise SystemExit(main())
