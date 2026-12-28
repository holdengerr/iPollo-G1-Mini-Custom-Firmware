#!/usr/bin/env python3
"""Pin the PR #22 source delta and exercise its reply branch with synthetic data."""

from __future__ import annotations

import difflib
from hashlib import sha256
import os
from pathlib import Path
import shlex
import subprocess


HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "longrun-ack-pair-v1" / "custom_mcu_host_longrun_ack_v1.lua"
SUCCESSOR = HERE / "custom_mcu_host_stale_cap_v1.lua"
PARENT_SHA256 = "d109870ee3ca067b58960dd3a602b4051d28cf0508231fa7200c1d9cf69dd1d6"
SUCCESSOR_SHA256 = "31006aa3bfb772522ab768c9502029856d4e0296832b14bab2c5f2c1f1cf86dd"


def normalized_lines(path: Path) -> list[str]:
    return path.read_bytes().decode("utf-8").replace("\r\n", "\n").splitlines(keepends=True)


def source_contract() -> str:
    assert sha256(PARENT.read_bytes()).hexdigest() == PARENT_SHA256
    assert sha256(SUCCESSOR.read_bytes()).hexdigest() == SUCCESSOR_SHA256
    source = "".join(normalized_lines(SUCCESSOR))
    diff = "".join(
        difflib.unified_diff(
            normalized_lines(PARENT),
            normalized_lines(SUCCESSOR),
            fromfile="PR22/current-host",
            tofile="stale-cap-v1",
        )
    )
    assert (HERE / "SOURCE_DIFF.txt").read_text(encoding="utf-8") == diff
    assert "if incoming_bytes>stale_raw_cap-stale_raw_bytes then" in source
    assert "error(\"stale pool reply raw aggregate cap exceeded; delivery state unknown\")" in source
    assert "assert(not awaiting_cmd01 and #rx==0 and #st.partial==0 and final_arm_word," in source
    assert "next(pending)==nil,\"bounded_window_expired\")" in source
    assert "assert(existing_pool_replies==\"y\"" in source
    assert "G1_STALE_REPLY_RAW_CAP_BYTES" in source
    assert (HERE / "SOURCE_SHA256SUMS").read_text(encoding="ascii") == (
        f"{SUCCESSOR_SHA256}  custom_mcu_host_stale_cap_v1.lua\n"
        f"{sha256(diff.encode()).hexdigest()}  SOURCE_DIFF.txt\n"
    )
    start = source.index("        if pending[id] then\n")
    stop = source.index("\n        end\n      end\n      end\n    end", start)
    return source[start : stop + len("\n        end")]


def lua_fixture(branch: str) -> str:
    # The tested branch is extracted verbatim from the versioned host, not a
    # hand-written Python model. Only its hardware/pool dependencies are stubs.
    return r'''
local pending, events, files, ledger_replies = {}, {}, {}, 0
local stale_raw_cap, stale_raw_bytes, stale_raw_count = 120, 0, 0
local raw_ok_count, raw_ok_bytes = 0, 0
local run_dir, ledger_helper, ledger_path, epoch_id = "/fixture", "helper", "journal", "epoch"
local function mono() return 1 end
local function emit(x) events[#events+1]=x end
local function file(path, bytes) files[path]=bytes end
local function sha(path) assert(files[path]); return "synthetic-sha" end
local function clean_submit_reply() return fixture_class end
local function ledger_call(_, _, operation)
  assert(operation=="reply"); ledger_replies=ledger_replies+1; return "ok"
end
local function safe_success_raw() return nil end
local function one(reply_id, raw, class)
  id, line, fixture_class = reply_id, raw, class
  obj={id=reply_id}; pending[id]={submit_ns=0}
''' + branch + r'''
end
local first=string.rep("a",99)
one("1000",first,"stale-32503")
assert(ledger_replies==1 and pending["1000"]==nil)
assert(stale_raw_bytes==100 and stale_raw_count==1)
assert(files["/fixture/pool-stale-reply-1000.bin"]==first.."\n")
local ok,err=pcall(one,"1001",first,"stale-32503")
assert(not ok and string.find(err,"aggregate cap exceeded",1,true),tostring(err))
assert(ledger_replies==1 and pending["1001"]~=nil)
assert(files["/fixture/pool-stale-reply-1001.bin"]==nil)
assert(events[#events].event=="stale_pool_reply_capture_cap")
assert(events[#events].saved_bytes==100 and events[#events].incoming_bytes==100)
assert(events[#events].cap_bytes==120 and events[#events].submit_id=="1001")
-- The real host requires pending==nil before it commits final ARM.
assert(next(pending)~=nil)
pending={}; files={}; events={}; ledger_replies=0
stale_raw_cap,stale_raw_bytes,stale_raw_count=200,0,0
one("2000",first,"stale-32503")
one("2001",first,"stale-32503")
assert(ledger_replies==2 and next(pending)==nil and stale_raw_bytes==200)
pending={}; files={}; events={}; ledger_replies=0
stale_raw_cap,stale_raw_bytes,stale_raw_count=120,0,0
one("3000","synthetic-ok-reply","ok-null")
assert(ledger_replies==1 and next(pending)==nil and stale_raw_bytes==0)
assert(events[#events].event=="pool_response" and events[#events].pool_accepted)
print("PASS ARM Lua synthetic cap-hit, unresolved pending, room and ordinary reply")
'''


def main() -> None:
    actual = {path.name for path in HERE.iterdir() if path.is_file()}
    allowed = {
        ".gitattributes",
        "README.md",
        "SOURCE_DIFF.txt",
        "SOURCE_SHA256SUMS",
        "custom_mcu_host_stale_cap_v1.lua",
        "test_source_contract.py",
    }
    assert actual == allowed, (actual - allowed, allowed - actual)
    branch = source_contract()
    command = os.environ.get("G1_LUA_COMMAND")
    if command:
        argv = shlex.split(command)
        assert argv[-1] == "-", "G1_LUA_COMMAND must end with '-' for stdin"
        completed = subprocess.run(
            argv,
            input=lua_fixture(branch),
            text=True,
            capture_output=True,
            timeout=15,
            check=False,
        )
        assert completed.returncode == 0, (completed.stdout, completed.stderr)
        assert "PASS ARM Lua synthetic" in completed.stdout
        print(completed.stdout.strip())
    else:
        print("SKIP synthetic Lua execution (set G1_LUA_COMMAND)")
    print("PASS exact PR22 source hash, successor hash, diff and public allowlist")


if __name__ == "__main__":
    main()
