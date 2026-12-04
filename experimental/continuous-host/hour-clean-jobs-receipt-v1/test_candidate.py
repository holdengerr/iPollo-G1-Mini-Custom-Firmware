"""Deterministic source-diff and receipt-shape checks; no miner or pool access."""
from pathlib import Path
import argparse
import difflib
import hashlib
import json
import re
import subprocess
import tempfile
from build_candidate import BASE_SHA256, CANDIDATE_SHA256, build

CANDIDATE = Path(__file__).with_name("custom_mcu_host_async_clean_receipt_v1.lua")


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def receipt_class(value, present=True):
    # Reference for the explicit Lua branches below, including invalid types.
    if not present:
        return "missing"
    if value is True:
        return "true"
    if value is False:
        return "false"
    return "other"


def to_wsl(path):
    path = path.resolve()
    return "/mnt/" + path.drive[0].lower() + path.as_posix()[2:]


def test(base_path, rootfs):
    base = base_path.read_text(encoding="utf-8")
    candidate = CANDIDATE.read_text(encoding="utf-8")
    assert sha(base_path) == BASE_SHA256
    assert build(base_path.read_bytes()) == CANDIDATE.read_bytes()
    pins = json.loads(CANDIDATE.with_name("PINS.json").read_text(encoding="utf-8"))
    assert pins["base_host_sha256"] == BASE_SHA256
    assert pins["candidate_host_sha256"] == CANDIDATE_SHA256 == sha(CANDIDATE)
    assert pins["source_hunks"] == 2 and pins["runtime_policy_changes"] == 0
    diff = list(difflib.unified_diff(base.splitlines(), candidate.splitlines()))
    hunks = [line for line in diff if line.startswith("@@")]
    assert len(hunks) == 2, hunks
    assert 'if j.clean_jobs==true then clean_state="true"' in candidate
    assert 'elseif j.clean_jobs==false then clean_state="false"' in candidate
    assert 'elseif j.clean_jobs==nil then clean_state="missing" end' in candidate
    assert 'local clean_state="other"' in candidate
    assert 'clean_jobs_receipt=clean_state' in candidate
    assert 'latest=j; local notice_ns=mono()' in candidate
    assert 'monotonic_ns=notice_ns,notice_monotonic_ns=notice_ns' in candidate
    assert 'clean_jobs=j.clean_jobs_receipt,pool_generation=pool_generation' in candidate
    assert [receipt_class(True), receipt_class(False), receipt_class(None, False),
            receipt_class("true")] == ["true", "false", "missing", "other"]
    # All additions are restricted to the parser's receipt and one pool_job event.
    added = "\n".join(line[1:] for line in diff if line.startswith("+") and not line.startswith("+++"))
    assert "pool_submit" not in added and "result_quarantined" not in added
    assert "password" not in added and "login" not in added
    assert not re.search(r"(token|secret|credential|raw_frame)=", added)
    # The sole altered existing event contains only bounded metadata.
    event = re.search(r'emit\(\{event="pool_job",.*?\}\)', candidate, re.S).group()
    assert "prepow" not in event and "pre_pow" not in event
    assert "secret" not in event and "login" not in event
    # Execute the actual extracted parser and event expressions under the
    # archived target Lua 5.1 using local QEMU. This never starts the host.
    parser = candidate.split("local function pool_job(j)\n", 1)[1].split("\nlocal function same_job", 1)[0]
    event_stmt = re.search(r'latest=j; local notice_ns=mono\(\)\s+emit\(\{event="pool_job",.*?\}\)', candidate, re.S).group()
    lua = '''local function unhex(s) return s end
local function pool_job(j)
''' + parser + '''
local observed
local function emit(t) observed=t end
local function mono() return 123456789 end
local function check(flag, expected, present)
  local x={pre_pow=string.rep("0",476),difficulty=1,job_id=7,height=99}
  if present then x.clean_jobs=flag end
  local j=assert(pool_job(x))
  assert(j.clean_jobs_receipt==expected)
  ''' + event_stmt + '''
  assert(observed.event=="pool_job")
  assert(observed.monotonic_ns==123456789 and observed.notice_monotonic_ns==123456789)
  assert(observed.clean_jobs==expected)
  assert(observed.pool_job_id==7 and observed.height==99)
  assert(observed.pre_pow==nil and observed.prepow==nil and observed.password==nil)
end
check(true,"true",true)
check(false,"false",true)
check(nil,"missing",false)
check("true","other",true)
print("lua_receipt_pass")
'''
    with tempfile.NamedTemporaryFile("w", suffix=".lua", dir=CANDIDATE.parent,
                                     delete=False, encoding="utf-8") as f:
        f.write(lua)
        tmp = Path(f.name)
    try:
        wsl_path = to_wsl(tmp)
        wsl_rootfs = to_wsl(rootfs)
        result = subprocess.run(["wsl.exe", "-e", "sh", "-lc",
                                 "qemu-arm -L " + wsl_rootfs + " " +
                                 wsl_rootfs + "/usr/bin/lua " + wsl_path],
                                capture_output=True, text=True, timeout=20, check=True)
        assert result.stdout.strip() == "lua_receipt_pass", result.stdout
        syntax = subprocess.run(["wsl.exe", "-e", "sh", "-lc",
                                 "qemu-arm -L " + wsl_rootfs + " " + wsl_rootfs +
                                 "/usr/bin/lua -e 'assert(loadfile(\"" + to_wsl(CANDIDATE) +
                                 "\"));print(\"syntax_ok\")'"],
                                capture_output=True, text=True, timeout=20, check=True)
        assert syntax.stdout.strip() == "syntax_ok", syntax.stdout
    finally:
        tmp.unlink(missing_ok=True)
    print("PASS: two observational hunks; actual target Lua 5.1 parser/event true/false/missing/other and timestamp; redacted event")
    print("candidate_sha256=" + sha(CANDIDATE))


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--base", required=True, type=Path, help="external frozen hour-v8 host Lua")
    p.add_argument("--lua-rootfs", required=True, type=Path, help="external ARM Lua 5.1 rootfs for QEMU")
    args = p.parse_args()
    test(args.base, args.lua_rootfs)
