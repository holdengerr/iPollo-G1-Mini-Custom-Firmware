"""Offline prototype of stock-style asynchronous CMD00 replacement.

This models host scheduling and attribution only. The current guarded MCU image
does not accept replacement CMD00 while waiting for READY; a new MCU version is
required before this policy can run on hardware.
"""
from __future__ import annotations

from binascii import crc_hqx
from dataclasses import dataclass, field
from hashlib import sha256
from typing import Callable


@dataclass(frozen=True)
class Job:
    job_id: int
    height: int
    prepow: bytes
    difficulty: int
    pool_generation: int = 1

    def __post_init__(self) -> None:
        if len(self.prepow) != 238 or not 1 <= self.difficulty <= 0xFFFFFFFF:
            raise ValueError("invalid pool job")


@dataclass(frozen=True)
class Work:
    generation: int
    job: Job
    seed: bytes
    frame: bytes
    sha256: str
    sent_ms: int


def frame_for(job: Job, seed: bytes) -> bytes:
    if len(seed) != 8:
        raise ValueError("seed must be 8 bytes")
    # Same node-zero body and eight-byte difficulty trailer as the shipped host.
    body = bytes((0, 0)) + job.prepow + seed + job.difficulty.to_bytes(8, "big")
    return b"\xff\x55" + body + crc_hqx(body, 0).to_bytes(2, "big")


def lane_two_seed(raw: bytes) -> bytes:
    if len(raw) != 8:
        raise ValueError("seed source must yield 8 bytes")
    b = raw[2]
    return raw[:2] + bytes(((b // 64) * 64 + (b % 16) + 32, 0)) + raw[4:]


@dataclass
class StockMimicHost:
    seed_source: Callable[[], bytes]
    max_work: int = 4
    no_proof_refresh_ms: int = 10000
    same_height_grace_ms: int = 30000
    state: str = "RUNNING"
    latest: Job | None = None
    current: Work | None = None
    tracked: list[Work] = field(default_factory=list)
    events: list[dict] = field(default_factory=list)

    def _dispatch(self, job: Job, now_ms: int, reason: str) -> Work | None:
        if self.state != "RUNNING" or len(self.tracked) >= self.max_work:
            self.events.append(dict(event="dispatch_held", reason="work_budget"))
            return None
        seed = lane_two_seed(self.seed_source())
        if len(seed) != 8 or any(w.seed == seed for w in self.tracked):
            self.stop("nonunique_seed")
            return None
        frame = frame_for(job, seed)
        assert len(frame) == 260
        w = Work(len(self.tracked) + 1, job, seed, frame, sha256(frame).hexdigest(), now_ms)
        self.tracked.append(w)
        self.current = w
        self.events.append(dict(event="cmd00_enqueued", generation=w.generation,
                                job_id=job.job_id, height=job.height,
                                pool_generation=job.pool_generation,
                                difficulty=str(job.difficulty), seed_hex=seed.hex(),
                                cmd00_sha256=w.sha256, reason=reason, at_ms=now_ms))
        return w

    def job(self, job: Job, now_ms: int) -> Work | None:
        if self.state != "RUNNING":
            return None
        changed = self.latest != job
        self.latest = job
        self.events.append(dict(event="pool_job", job_id=job.job_id,
                                height=job.height, changed=changed, at_ms=now_ms))
        if changed:
            return self._dispatch(job, now_ms, "changed_job")
        return None

    def no_proof_deadline(self, now_ms: int) -> Work | None:
        if self.state != "RUNNING" or self.latest is None or self.current is None:
            return None
        if now_ms - self.current.sent_ms < self.no_proof_refresh_ms:
            return None
        return self._dispatch(self.latest, now_ms, "no_proof_refresh")

    def result(self, cmd04: bytes, now_ms: int,
               exact_verifier: Callable[[bytes, bytes], bool]) -> Work | None:
        if self.state != "RUNNING":
            return None
        # Exact verifier must check the full frame, returned nonce and 42-edge
        # cycle for each retained CMD00. A seed/nonce alias is only a hint.
        matches = [w for w in self.tracked if exact_verifier(w.frame, cmd04)]
        if len(matches) != 1:
            self.events.append(dict(event="result_quarantined", reason=(
                "ambiguous_generation" if len(matches) > 1 else "no_exact_match"),
                match_generations=[w.generation for w in matches], at_ms=now_ms))
            return None
        w = matches[0]
        if self.latest is None or w.job.pool_generation != self.latest.pool_generation:
            reason = "pool_generation_changed"
        elif w.job.height != self.latest.height:
            reason = "height_changed"
        elif w.job != self.latest and now_ms - w.sent_ms > self.same_height_grace_ms:
            reason = "same_height_grace_expired"
        else:
            reason = None
        if reason:
            self.events.append(dict(event="result_quarantined", reason=reason,
                                    match_generations=[w.generation], at_ms=now_ms))
            return None
        self.events.append(dict(event="pool_submit_candidate", generation=w.generation,
                                job_id=w.job.job_id, height=w.job.height,
                                difficulty=str(w.job.difficulty), cmd00_sha256=w.sha256,
                                at_ms=now_ms))
        return w

    def stop(self, reason: str) -> None:
        self.state = "STOPPED"
        self.events.append(dict(event="stop", reason=reason))

    def fault(self, category: str) -> None:
        if category in {"G1_IO", "G1_RECOVERY", "THERMAL", "UART_OWNER_LOST", "POOL_DISCONNECT"}:
            self.stop(category)
        else:
            raise ValueError("unhandled fault category")
