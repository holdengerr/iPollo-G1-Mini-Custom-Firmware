#!/usr/bin/env python3
"""Exact public-host delta and optional Lua 5.1 marker-contract replay."""

from difflib import unified_diff
from hashlib import sha256
from pathlib import Path
import os
import shlex
import subprocess

HERE = Path(__file__).resolve().parent
PARENT = HERE.parent / "active-reconnect-v1" / "custom_mcu_host_active_reconnect_v1.lua"
CANDIDATE = HERE / "custom_mcu_host_longrun_ack_v1.lua"
MCU = HERE.parents[1] / "g22-longrun-ack-marker-v1" / "async_runtime.c"
PARENT_SHA = "1193fec2d1da753c201ab6e55bc3594ddb3dafaf94d2b3758b60d2439b5226dd"
CANDIDATE_SHA = "d109870ee3ca067b58960dd3a602b4051d28cf0508231fa7200c1d9cf69dd1d6"
MCU_IMAGE_SHA = "89ce434bb7f6551ffc0a973f3eeba1d0582859c2a13cbd3dff9bf2299c833840"

parent_bytes = PARENT.read_bytes()
candidate_bytes = CANDIDATE.read_bytes()
assert sha256(parent_bytes).hexdigest() == PARENT_SHA
assert sha256(candidate_bytes).hexdigest() == CANDIDATE_SHA
parent = parent_bytes.decode("utf-8")
candidate = candidate_bytes.decode("utf-8")

changes = (
    ('image_sha=="f58c2725fcd2fb1ac52de7e62dc5520d5388b610e6488589ff4a17443f1e2e33"',
     'image_sha=="' + MCU_IMAGE_SHA + '"'),
)
expected = parent
for old, new in changes:
    assert expected.count(old) == 1, old
    expected = expected.replace(old, new, 1)
assert candidate == expected, "unreviewed source change"
assert len(changes) == 1
assert 'max_work <= 1024' in candidate and 'expected_arm>1025' in candidate
assert 'generation>1024 then return nil end' in candidate
assert 'if word==0x4de10000+generation then return "full_generation_ack_pending" end' in candidate
assert 'word==0x4dc30000+prior_generation or' in candidate
assert MCU_IMAGE_SHA in (HERE.parents[1] / "g22-longrun-ack-marker-v1" / "README.md").read_text()
mcu = MCU.read_text()
assert 's->core.generation <= 240u)) {' in mcu
assert 'write32(RESULT_SLOT, UINT32_C(0x4de10000) | (generation & 0xffffu));' in mcu

diff = ''.join(unified_diff(parent.splitlines(True), candidate.splitlines(True),
                            fromfile='active-reconnect-v1/custom_mcu_host_active_reconnect_v1.lua',
                            tofile='longrun-ack-pair-v1/custom_mcu_host_longrun_ack_v1.lua', n=4))
assert (HERE / 'SOURCE_DIFF.txt').read_text(encoding='utf-8') == diff

lua_command = os.getenv('G1_LUA_COMMAND')
if lua_command:
    a = candidate.index('local function decode_arm(')
    b = candidate.index('local function record_rescue_receipt(', a)
    c = candidate.index('local function prior_ack_pending_marker(')
    d = candidate.index('local function pool_config(', c)
    script = candidate[a:b] + '\n' + candidate[c:d] + '''
local function ack_gate(word, generation)
  return word==0x4dc30000+generation or prior_ack_pending_marker(word,generation)
end
assert(ack_gate(0x4dc30000+240,240))
assert(not ack_gate(0x4de10000+240,240))
for _,gen in ipairs({241,255,256,260,1024}) do
  local word=0x4de10000+gen
  assert(prior_ack_pending_marker(word,gen)=="full_generation_ack_pending")
  assert(not ack_gate(word+1,gen))
  assert(not ack_gate(0x50000000+gen,gen))
  local arm=decode_arm(0x4dc10000+gen+1,gen+1)
  assert(arm and arm.generation==gen+1)
end
assert(decode_arm(0x4dc100f1,241))
assert(not decode_arm(0x4dc10000,256))
assert(decode_arm(0x4dc10401,1025))
assert(not decode_arm(0x4dc10402,1026))
print("LONGRUN_260_LUA_CONTRACT_PASS")
'''
    result = subprocess.run(shlex.split(lua_command), input=script,
                            text=True, capture_output=True, timeout=30)
    assert result.returncode == 0, result.stderr or result.stdout
    assert 'LONGRUN_260_LUA_CONTRACT_PASS' in result.stdout
    print(result.stdout.strip())
print('LONGRUN_260_SOURCE_CONTRACT_PASS parent=' + PARENT_SHA + ' candidate=' + CANDIDATE_SHA)
