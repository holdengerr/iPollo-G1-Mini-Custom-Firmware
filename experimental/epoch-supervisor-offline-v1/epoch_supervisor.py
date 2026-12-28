#!/usr/bin/env python3
"""Offline control contract for one transition between bounded MCU epochs.

The adapter is deliberately injected: this file contains no target transport,
loader command, pool client, or hardware operation. A future target adapter
requires a separate review. The transition intent is write-once per attempt.
"""
from __future__ import annotations

from contextlib import contextmanager
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import re
from typing import Protocol


STATUS = re.compile(
    r"^active=([0-9a-f]{32}) pool=(\d+) next=(\d+) pending=(\d+) "
    r"records=(\d+) segments=(\d+) arm_observed=(\d+)$"
)
HEX32 = re.compile(r"^[0-9a-f]{32}$")
HEX64 = re.compile(r"^[0-9a-f]{64}$")


class Hold(RuntimeError):
    pass


@dataclass(frozen=True)
class LedgerStatus:
    active: str
    pool: int
    next_id: int
    pending: int
    records: int
    segments: int
    arm_observed: int

    @classmethod
    def parse(cls, raw: str) -> "LedgerStatus":
        found = STATUS.fullmatch(raw.strip())
        if not found or raw.count("\n") > 1:
            raise Hold("malformed durable ledger status")
        active, *numbers = found.groups()
        return cls(active, *map(int, numbers))


@dataclass(frozen=True)
class Receipt:
    exit_code: int
    retired: bool
    stdout: str
    stderr: str


class Adapter(Protocol):
    ledger_root: Path
    @contextmanager
    def exclusive(self): ...
    def quiet_and_safe(self) -> bool: ...
    def ledger_status(self) -> str: ...
    def load(self, image: Path) -> Receipt: ...
    def run_host(self, epoch: str, pool: int, max_work: int) -> Receipt: ...


@dataclass(frozen=True)
class Pins:
    image: Path
    image_sha256: str
    host: Path
    host_sha256: str
    loader_expected_line: str
    loader_crc_line: str
    prior_epoch: str
    prior_final_arm: int
    max_work: int

    def validate(self) -> None:
        if not (HEX64.fullmatch(self.image_sha256) and HEX64.fullmatch(self.host_sha256)
                and HEX32.fullmatch(self.prior_epoch) and 1 <= self.max_work <= 1024
                and 1 <= self.prior_final_arm <= 1025):
            raise Hold("invalid identity or work cap")
        for path, expected in ((self.image, self.image_sha256), (self.host, self.host_sha256)):
            if path.is_symlink() or not path.is_file():
                raise Hold("missing or linked candidate")
            if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
                raise Hold("candidate identity mismatch")
        if not (self.loader_expected_line.startswith("expected app_code=")
                and self.loader_crc_line == self.loader_expected_line.replace("expected ", "crc live ", 1)):
            raise Hold("loader receipt pins absent")


def _exact_once(lines: str, expected: str) -> bool:
    return lines.splitlines().count(expected) == 1


def _loader_receipt_ok(receipt: Receipt, pins: Pins) -> bool:
    expected = pins.loader_expected_line
    want = expected.replace("expected ", "crc want ", 1)
    live = pins.loader_crc_line
    lines = receipt.stdout.splitlines()
    crc_lines = [line for line in lines if line.startswith(("expected ", "crc want ", "crc live "))]
    return (receipt.exit_code == 0 and receipt.retired
            and sorted(crc_lines) == sorted([expected, want, live])
            and _exact_once(receipt.stderr, "mcu-loader bus=0 stage=verify result=ok"))


def _write_intent(path: Path, body: dict) -> None:
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL
    if hasattr(os, "O_NOFOLLOW"):
        flags |= os.O_NOFOLLOW
    fd = os.open(path, flags, 0o600)
    try:
        with os.fdopen(fd, "w", encoding="ascii") as stream:
            json.dump(body, stream, sort_keys=True)
            stream.write("\n")
            stream.flush()
            os.fsync(stream.fileno())
    finally:
        parent_fd = os.open(path.parent, os.O_RDONLY)
        try:
            os.fsync(parent_fd)
        finally:
            os.close(parent_fd)


def _complete_intent(path: Path, status: LedgerStatus) -> None:
    body = json.loads(path.read_text("ascii"))
    body.update(state="bounded_epoch_complete", final_arm=status.arm_observed,
                final_pool=status.pool, final_next_id=status.next_id)
    temporary = path.with_name(path.name + ".tmp")
    _write_intent(temporary, body)
    os.replace(temporary, path)
    parent_fd = os.open(path.parent, os.O_RDONLY)
    try:
        os.fsync(parent_fd)
    finally:
        os.close(parent_fd)


def _prior_intents_complete(parent: Path, before: LedgerStatus, pins: Pins,
                            adapter: Adapter) -> bool:
    seen_epochs = set()
    matched = 0
    any_intent = False
    for path in parent.glob("*.intent.json"):
        any_intent = True
        if path.is_symlink() or not path.is_file():
            return False
        try:
            record = json.loads(path.read_text("ascii"))
        except (OSError, ValueError, UnicodeError):
            return False
        if (record.get("state") != "bounded_epoch_complete"
                or not isinstance(record.get("from"), str)
                or not HEX32.fullmatch(record["from"])
                or not isinstance(record.get("to"), str)
                or not HEX32.fullmatch(record["to"])
                or record["from"] == record["to"]
                or path.name != record["to"] + ".intent.json"
                or record["to"] in seen_epochs
                or not isinstance(record.get("image_sha256"), str)
                or not HEX64.fullmatch(record["image_sha256"])
                or not isinstance(record.get("host_sha256"), str)
                or not HEX64.fullmatch(record["host_sha256"])):
            return False
        seen_epochs.add(record["to"])
        numeric = ("pool", "next_id", "max_work", "final_arm", "final_pool", "final_next_id")
        if any(type(record.get(key)) is not int for key in numeric):
            return False
        if (record["pool"] < 1 or record["next_id"] < 1
                or not 1 <= record["max_work"] <= 1024
                or record["final_arm"] != record["max_work"] + 1
                or record["final_pool"] < record["pool"]
                or record["final_next_id"] < record["next_id"]):
            return False
        if record["final_pool"] > record["pool"]:
            historical = LedgerStatus(record["to"], record["final_pool"],
                                      record["final_next_id"], 0, 0, 0, record["final_arm"])
            try:
                _certify_terminal_pool(adapter.ledger_root, historical,
                                       record["pool"], record["max_work"])
            except (Hold, OSError, ValueError):
                return False
        if record["to"] == before.active:
            matched += 1
            if (record["final_pool"] != before.pool
                    or record["final_next_id"] != before.next_id
                    or record["final_arm"] != before.arm_observed
                    or record["final_arm"] != pins.prior_final_arm):
                return False
    return not any_intent or matched == 1


def _ledger_bodies(root: Path) -> list[str]:
    """Read the native segment checksums and HEAD chain, without editing them."""
    if root.is_symlink() or not root.is_dir():
        raise Hold("ledger root type")
    head_path = root / "HEAD"
    if head_path.is_symlink() or not head_path.is_file():
        raise Hold("ledger HEAD type")
    head = head_path.read_text("ascii")
    match = re.fullmatch(r"G22SEG1\|([0-3])\|([0-9a-f]{64})\n", head)
    if not match:
        raise Hold("ledger HEAD shape")
    last, expected_chain = int(match[1]), match[2]
    expected_names = {"root.lock", "HEAD"} | {f"segment.{i:06d}" for i in range(last + 1)}
    if {p.name for p in root.iterdir()} != expected_names:
        raise Hold("ledger root entries")
    chain = "0" * 64
    bodies: list[str] = []
    for index in range(last + 1):
        path = root / f"segment.{index:06d}"
        if path.is_symlink() or not path.is_file():
            raise Hold("ledger segment type")
        raw = path.read_bytes()
        if not 1 <= len(raw) <= 1_048_576:
            raise Hold("ledger segment size")
        at = 0
        count = 0
        while at < len(raw):
            if len(raw) - at < 70:
                raise Hold("torn ledger record")
            size = int.from_bytes(raw[at:at + 4], "big")
            if not 2 <= size <= 512 or at + 68 + size > len(raw):
                raise Hold("ledger record length")
            digest = raw[at + 4:at + 68]
            body = raw[at + 68:at + 68 + size]
            if digest != hashlib.sha256(body).hexdigest().encode("ascii") or b"\0" in body:
                raise Hold("ledger record checksum")
            try:
                bodies.append(body.decode("ascii"))
            except UnicodeError as exc:
                raise Hold("ledger record encoding") from exc
            at += 68 + size
            count += 1
        if not 1 <= count <= 4096:
            raise Hold("ledger segment record count")
        segment_hash = hashlib.sha256(raw).hexdigest()
        chain = hashlib.sha256(f"{index:06d}|{chain}|{segment_hash}".encode("ascii")).hexdigest()
    if chain != expected_chain or len(bodies) > 16384:
        raise Hold("ledger HEAD mismatch or record cap")
    return bodies


def _certify_terminal_pool_checked(root: Path, after: LedgerStatus, start_pool: int,
                                   max_work: int) -> tuple[int, ...]:
    """Require one exact P record for every reconnect, then the final O."""
    records = _ledger_bodies(root)
    current: list[str] = []
    tracking = False
    for body in records:
        fields = body.split("|")
        if fields[0] == "E" and len(fields) == 5:
            if tracking:
                break
            if fields[1] == after.active:
                current = [body]
                tracking = True
        elif tracking:
            current.append(body)
    if not current:
        raise Hold("terminal epoch missing from ledger")
    entry = current[0].split("|")
    if int(entry[4]) != start_pool:
        raise Hold("terminal epoch initial pool mismatch")
    generation = start_pool
    advances = []
    observations = []
    seen_observation = False
    for body in current[1:]:
        parts = body.split("|")
        if parts[0] == "P":
            if (seen_observation or len(parts) != 3 or parts[1] != after.active
                    or int(parts[2]) != generation + 1):
                raise Hold("unsourced or nonsequential pool advance")
            if len(advances) >= 16:
                raise Hold("host reconnect budget exceeded")
            generation += 1
            advances.append(generation)
        elif parts[0] == "O":
            if len(parts) != 6 or parts[1] != after.active:
                raise Hold("terminal observation shape")
            observations.append(parts)
            seen_observation = True
    if (not advances or generation != after.pool or len(observations) != 1
            or int(observations[0][2]) != max_work + 1
            or int(observations[0][4]) != after.next_id
            or int(observations[0][5]) != after.pool):
        raise Hold("terminal pool lacks durable reconnect certificate")
    return tuple(advances)


def _certify_terminal_pool(root: Path, after: LedgerStatus, start_pool: int,
                           max_work: int) -> tuple[int, ...]:
    try:
        return _certify_terminal_pool_checked(root, after, start_pool, max_work)
    except (ValueError, UnicodeError) as exc:
        raise Hold("malformed durable pool certificate field") from exc


def run_one(adapter: Adapter, pins: Pins, intent: Path, epoch: str, pool: int) -> dict:
    """Perform one bounded transition; any ambiguity leaves an uncleared intent."""
    pins.validate()
    if not HEX32.fullmatch(epoch) or epoch == pins.prior_epoch or pool < 1:
        raise Hold("invalid next epoch")
    with adapter.exclusive():
        pins.validate()
        if intent.exists() or intent.is_symlink():
            raise Hold("prior transition intent requires reconciliation")
        if not adapter.quiet_and_safe():
            raise Hold("exclusive custody or safety not qualified")
        before = LedgerStatus.parse(adapter.ledger_status())
        if not _prior_intents_complete(intent.parent, before, pins, adapter):
            raise Hold("earlier transition intent not reconciled to ledger")
        if (before.active != pins.prior_epoch or before.pending != 0
                or before.arm_observed != pins.prior_final_arm
                or pool != before.pool + 1):
            raise Hold("prior epoch unresolved or pool generation discontinuity")
        _write_intent(intent, {"state": "transition_started", "from": before.active,
                               "to": epoch, "pool": pool, "next_id": before.next_id,
                               "max_work": pins.max_work,
                               "image_sha256": pins.image_sha256,
                               "host_sha256": pins.host_sha256})
        load = adapter.load(pins.image)
        if not _loader_receipt_ok(load, pins):
            raise Hold("incomplete or ambiguous MCU load; intent retained")
        pins.validate()
        if not adapter.quiet_and_safe():
            raise Hold("custody changed after MCU load; intent retained")
        # No host begins until the loader has retired with the exact pins.
        host = adapter.run_host(epoch, pool, pins.max_work)
        if host.exit_code != 0 or not host.retired:
            raise Hold("host failed or did not retire; delivery unknown")
        after = LedgerStatus.parse(adapter.ledger_status())
        if (after.active != epoch or after.pending != 0
                or after.arm_observed != pins.max_work + 1
                or after.next_id < before.next_id or after.pool < pool):
            raise Hold("terminal ARM/ledger settlement unqualified")
        advances: tuple[int, ...] = ()
        if after.pool != pool:
            advances = _certify_terminal_pool(adapter.ledger_root, after, pool, pins.max_work)
            if LedgerStatus.parse(adapter.ledger_status()) != after:
                raise Hold("ledger changed during reconnect certificate")
        _complete_intent(intent, after)
        return {"status": "bounded_epoch_complete", "epoch": epoch,
                "pool": after.pool, "next_id": after.next_id,
                "arm_observed": after.arm_observed,
                "durable_pool_advances": advances,
                "transition_intent": str(intent),
                "next_transition_contract_eligible": True}
