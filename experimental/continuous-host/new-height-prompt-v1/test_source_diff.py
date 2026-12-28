"""Verify the public host candidate against the pinned source-only parent."""

from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
BASE = HERE.parent / "success-reply-receipt-v1" / "custom_mcu_host_continuous_reconnect_v1.lua"
CANDIDATE = HERE / "custom_mcu_host_continuous_reconnect_v1.lua"
BASE_HASH = "d1d96512637637790727603053837d82f0477fe9e8df89483b15b1f772576110"
CANDIDATE_HASH = "e489f826082238c9744bbdfd402d5a9485a7b054f5b2c75b2cc49bd914430c25"


def checked_text(path: Path, expected_hash: str) -> str:
    data = path.read_bytes()
    assert sha256(data).hexdigest() == expected_hash, f"source hash changed: {path}"
    return data.decode("utf-8")


base = checked_text(BASE, BASE_HASH)
candidate = checked_text(CANDIDATE, CANDIDATE_HASH)
old = "local prompt_height=current.opportunistic_renewal and\n                              current.pool_generation==pool_generation and"
new = "local prompt_height=current.pool_generation==pool_generation and"
old_reason = 'dispatch(latest,"new_height_after_renewal")'
new_reason = 'dispatch(latest,"new_height_prompt")'
assert base.count(old) == 1
assert base.count(old_reason) == 1
assert candidate == base.replace(old, new).replace(old_reason, new_reason)

start = candidate.index("    if initial_arm and st.logged_in and latest and not awaiting_cmd01 and not awaiting_arm and")
end = candidate.index("    if #tracked>=max_work and not current", start)
branch = candidate[start:end]
for guard in (
    "#tracked<max_work",
    "current.pool_generation==pool_generation",
    "latest.height>current.job.height and not normal_ready",
    "now-current.sent_ns>=prompt_interval_ns",
    "now-prior_prompt>=prompt_interval_ns",
    "#prompt_times<prompt_max_per_minute",
    "distinct_ok",
):
    assert guard in branch, f"missing scheduling guard: {guard}"
assert branch.count(new_reason) == 1
print("SOURCE_DIFF_PASS: exact two-edit bounded new-height prompt")
