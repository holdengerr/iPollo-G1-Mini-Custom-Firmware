"""Reproduce the receipt-only Lua source from an externally supplied frozen hour host."""

import argparse
import hashlib
from pathlib import Path

BASE_SHA256 = "b9ed7d5d70c0ba2653e841cc0382ecd8cda1c2ce8e16825fffc96df883f0ecf8"
CANDIDATE_SHA256 = "340cefd47c3eb015fcded3deed02a3a9ddbb1779a8577b7e0a2faf7abe651531"

OLD_PARSER = '''  return {prepow=unhex(j.pre_pow),difficulty=d,difficulty_text=string.format("%.0f",d),job_id=id,height=height}
end
local function same_job'''
NEW_PARSER = '''  -- Observation only. Never use this field in work selection or proof admission.
  local clean_state="other"
  if j.clean_jobs==true then clean_state="true"
  elseif j.clean_jobs==false then clean_state="false"
  elseif j.clean_jobs==nil then clean_state="missing" end
  return {prepow=unhex(j.pre_pow),difficulty=d,difficulty_text=string.format("%.0f",d),job_id=id,height=height,
          clean_jobs_receipt=clean_state}
end
local function same_job'''

OLD_EVENT = '''          latest=j; emit({event="pool_job",monotonic_ns=mono(),pool_generation=pool_generation,
                          pool_job_id=j.job_id,height=j.height,difficulty=j.difficulty_text})'''
NEW_EVENT = '''          latest=j; local notice_ns=mono()
          emit({event="pool_job",monotonic_ns=notice_ns,notice_monotonic_ns=notice_ns,
                clean_jobs=j.clean_jobs_receipt,pool_generation=pool_generation,
                pool_job_id=j.job_id,height=j.height,difficulty=j.difficulty_text})'''


def digest(data):
    return hashlib.sha256(data).hexdigest()


def build(base_bytes):
    if digest(base_bytes) != BASE_SHA256:
        raise ValueError("external base host SHA-256 mismatch")
    text = base_bytes.decode("utf-8")
    for old, new in ((OLD_PARSER, NEW_PARSER), (OLD_EVENT, NEW_EVENT)):
        if text.count(old) != 1:
            raise ValueError("expected unique source anchor is absent")
        text = text.replace(old, new, 1)
    result = text.encode("utf-8")
    if digest(result) != CANDIDATE_SHA256:
        raise ValueError("candidate source SHA-256 mismatch")
    return result


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--base", type=Path, required=True, help="external frozen hour-v8 host Lua")
    parser.add_argument("--output", type=Path, help="write reconstructed candidate here")
    args = parser.parse_args()
    result = build(args.base.read_bytes())
    pinned = Path(__file__).with_name("custom_mcu_host_async_clean_receipt_v1.lua")
    if pinned.read_bytes() != result:
        raise SystemExit("checked-in candidate differs from deterministic build")
    if args.output:
        args.output.write_bytes(result)
    print("candidate_sha256=" + digest(result))


if __name__ == "__main__":
    main()
