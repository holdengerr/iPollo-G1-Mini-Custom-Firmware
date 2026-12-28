"""Prepare the Timer0-owned bootstrap source in memory."""

from hashlib import sha256

BASELINE_SHA256 = "edf5bfaffe7d72418a6ee2d657379dc0c3536a8526b93049fd3aa7d537e4464f"
BEFORE = b'__asm__ volatile("csrs mie, %0\\n csrsi mstatus, 8"'
AFTER = b'__asm__ volatile("csrw mie, %0\\n csrsi mstatus, 8"'


def owned_source(source: bytes) -> bytes:
    """Replace the retained mask merge by exact ownership of the Timer0 bit."""
    if sha256(source).hexdigest() != BASELINE_SHA256 or source.count(BEFORE) != 1:
        raise ValueError("Expected frozen bootstrap source and one exact Timer0 anchor")
    return source.replace(BEFORE, AFTER)
