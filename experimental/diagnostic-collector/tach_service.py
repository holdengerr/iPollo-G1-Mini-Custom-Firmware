"""Experimental beta.1 only. Keep tach acquisition independent of miner lifetime."""
from hashlib import sha256
import subprocess as sp

SERVICE = "etc/init.d/g1-tach"
LINK = "etc/rc.d/S98g1-tach"
LUA = "usr/bin/custom-grin-miner.lua"
INIT = "etc/init.d/custom-miner"
BOOT = b"""#!/bin/sh /etc/rc.common
START=98
USE_PROCD=1
start_service() {
    procd_open_instance "onboard"
    procd_set_param command /usr/bin/custom-fantach /tmp/custom-fan-rpm.txt
    procd_set_param pidfile /var/run/g1-tach.pid
    procd_set_param respawn 3600 2 5
    procd_close_instance
}
"""


def once(s, old, new=""):
    if s.count(old) != 1:
        raise ValueError("unexpected source shape")
    return s.replace(old, new)


def stage(root, changes):
    helper = root/"usr/bin/custom-fantach"
    if sha256(helper.read_bytes()).hexdigest() != "859930671fb670d624f329bd057acd7522dca40e62af5b7389a0982acf6edbbc":
        raise ValueError("unknown tach helper")
    for name in ("sbin/procd", "lib/functions/procd.sh", "etc/rc.common"):
        if not (root/name).is_file():
            raise ValueError(name)
    changes[INIT] = once(changes[INIT], b"\tkillall custom-fantach >/dev/null 2>&1 || true\n", b"")
    s = changes[LUA].decode()
    a = s.index("local function start_fan_tach_monitor()")
    b = s.index("local ddr_account_fields", a)
    s = s[:a] + """local function start_fan_tach_monitor()
  -- Only procd owns the tach helper. Never carry an old startup snapshot.
  stats.fan, stats.fan_rpm, stats.fan_rpm_edges = "", {}, {}
  stats.fan_source, stats.fan_rpm_source = "tach_pending", "tach_pending"
end

""" + s[b:]
    s = once(s, '  os.execute("killall custom-fantach >/dev/null 2>&1 || true")\n')
    s = once(s, 'local fan_tach_helper = os.getenv("FAN_TACH_HELPER") or "/usr/bin/custom-fantach"\n')
    s = once(s, 'fan = "5250 5220 5190 5160"', 'fan = ""')
    s = once(s, 'fan_rpm = {5250, 5220, 5190, 5160}', 'fan_rpm = {}')
    s = s.replace('"startup_cgminer_snapshot"', '"tach_pending"')
    a = s.index("local function poll_fan_tach()")
    b = s.index("  stats.fan_rpm = rpms", a)
    s = s[:a] + """local function poll_fan_tach()
  local function unavailable(reason)
    stats.fan, stats.fan_rpm, stats.fan_rpm_edges = "", {}, {}
    stats.fan_source, stats.fan_rpm_source = reason, reason
    stats.fan_rpm_updated_at = ""
    return false
  end
  local f = io.open(fan_tach_path, "r")
  if not f then return unavailable("tach_missing") end
  local line = f:read(257) or ""
  f:close()
  local vals = {}
  for token in line:gmatch("%S+") do
    if not token:match("^%d+$") or #token > 10 then return unavailable("tach_invalid") end
    vals[#vals+1] = tonumber(token)
  end
  if #line > 256 or line:sub(-1) ~= "\\n" or #vals ~= 9 then return unavailable("tach_invalid") end
  local epoch = vals[1]
  local age = os.time() - epoch
  if age < 0 or age > 5 then return unavailable("gpio_tach_stale") end
  local rpms = {}
  for i=1,4 do
    if vals[i+5] > 500 or vals[i+1] ~= 25 * vals[i+5] then return unavailable("tach_invalid") end
    rpms[i] = vals[i+1]
  end
""" + s[b:]
    s = once(s, "    local missing = 0\n    for _, rpm in ipairs(stats.fan_rpm) do",
             "    local missing = #stats.fan_rpm == 4 and 0 or 1\n    for _, rpm in ipairs(stats.fan_rpm) do")
    changes[LUA] = s.encode()
    if any(b"custom-fantach" in changes[k] for k in (LUA, INIT)):
        raise ValueError("miner still controls tach")
    sp.run(["sh", "-n"], input=BOOT, check=True)
    with (root/SERVICE).open("xb") as stream:
        stream.write(BOOT)
    (root/SERVICE).chmod(0o755)
    (root/LINK).symlink_to("../init.d/g1-tach")
    return {SERVICE, LINK}


def check_reader(root, tmp):
    code = (root/LUA).read_text()
    poll = code[code.index("local function poll_fan_tach()"):code.index("local last_mcu_poll_epoch")]
    script = """local stats = {}
local fan_tach_path = "test-rpm.txt"
os.time = function() return 100 end
""" + poll + r"""
local function sample(data)
  local f = assert(io.open(fan_tach_path, "w"))
  assert(f:write(data))
  assert(f:close())
  return poll_fan_tach()
end
local good = " 2500 2525 2550 2575 100 101 102 103\n"
for _, bad in ipairs({"94"..good, "101"..good, "100"..good.."1\n",
    "100"..good:sub(1,-2), "100 2501"..good:sub(6), "100 bad"..good}) do
  assert(sample("99"..good) and stats.fan_rpm[4]==2575)
  assert(not sample(bad) and #stats.fan_rpm==0 and stats.fan_rpm_updated_at=="")
end
assert(sample("100 0 2525 2550 2575 0 101 102 103\n") and stats.fan_rpm[1]==0)
assert(os.remove(fan_tach_path))
assert(not poll_fan_tach() and #stats.fan_rpm==0 and stats.fan_rpm_source=="tach_missing")
print("Packaged tach parser rejects stale, future, truncated, malformed and missing data")
"""
    sp.run(["qemu-arm", "-L", root, root/"usr/bin/lua", "-"], cwd=tmp,
           input=script.encode(), check=True, timeout=10)
