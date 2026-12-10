#!/usr/bin/env python3
"""Portable byte-exact guard for the active-work reconnect source change."""

from difflib import unified_diff
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "new-height-prompt-v1" / "custom_mcu_host_continuous_reconnect_v1.lua"
CANDIDATE = HERE / "custom_mcu_host_active_reconnect_v1.lua"
PARENT_SHA = "e489f826082238c9744bbdfd402d5a9485a7b054f5b2c75b2cc49bd914430c25"
CANDIDATE_SHA = "1193fec2d1da753c201ab6e55bc3594ddb3dafaf94d2b3758b60d2439b5226dd"

parent_bytes = PARENT.read_bytes()
candidate_bytes = CANDIDATE.read_bytes()
assert sha256(parent_bytes).hexdigest() == PARENT_SHA
assert sha256(candidate_bytes).hexdigest() == CANDIDATE_SHA
parent = parent_bytes.decode("utf-8")
candidate = candidate_bytes.decode("utf-8")

anchor1 = (
    "      local distinct_ok=not require_distinct or not prior or latest.prepow~=prior.job.prepow\n"
    "      if not current then\n"
)
replacement1 = (
    "      local distinct_ok=not require_distinct or not prior or latest.prepow~=prior.job.prepow\n"
    "      -- A clean pool reconnect can repeat the complete job while an old-session\n"
    "      -- work is still running. Its proofs are ineligible in the new pool epoch;\n"
    "      -- replace it with a new seed after the new session is logged in.\n"
    "      local active_reconnected_same_job=current and\n"
    "          current.pool_generation<pool_generation and\n"
    "          current.job_key==job_key(latest) and next(pending)==nil and #rx==0\n"
    "      if not current then\n"
)
anchor2 = "      elseif distinct_ok then\n"
replacement2 = (
    "      elseif active_reconnected_same_job then\n"
    "        dispatch(latest,\"same_job_seed_after_active_reconnect\")\n"
    "      elseif distinct_ok then\n"
)
assert parent.count(anchor1) == parent.count(anchor2) == 1
expected = parent.replace(anchor1, replacement1, 1).replace(anchor2, replacement2, 1)
assert candidate == expected, "candidate has changes beyond the reviewed two insertion sites"
assert len(candidate.splitlines()) - len(parent.splitlines()) == 8

diff = "".join(unified_diff(
    parent.splitlines(keepends=True), candidate.splitlines(keepends=True),
    fromfile="new-height-prompt-v1/custom_mcu_host_continuous_reconnect_v1.lua",
    tofile="active-reconnect-v1/custom_mcu_host_active_reconnect_v1.lua",
    n=4,
))
assert (HERE / "SOURCE_DIFF.txt").read_text(encoding="utf-8") == diff
print("ACTIVE_RECONNECT_SOURCE_DIFF_PASS parent=" + PARENT_SHA + " candidate=" + CANDIDATE_SHA)
