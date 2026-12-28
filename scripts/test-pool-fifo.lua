-- Extract production helpers without executing the service or starting a socket.
local path="src/miner/custom-grin-miner.lua"
assert(loadfile(path))
local f=assert(io.open(path))
local src=f:read("*a")
f:close()
local function part(a,b)
  local i=assert(src:find(a,1,true))
  return src:sub(i,assert(src:find(b,i,true))-1)
end
stats={stratum_connected=true,submit_pending=2,submit_abandoned=0,stratum_client_reconnects=0}
function fan_now() return 200 end
local send=assert(loadstring(part("local function fifo_guard()", "local function stratum_send(st")..
  "\nreturn stratum_send_raw"))()
local function disposition()
  local fd=assert(io.open("/proc/self/status"))
  local s=fd:read("*a")
  fd:close()
  return assert(s:match("SigIgn:%s*(%x+)"))
end
local before=disposition()
if arg[1]=="broken" then
  local s={writer=io.stdout}
  assert(not send(s,"test") and s.write_failed and not stats.stratum_connected)
  assert(before==disposition())
  io.stderr:write("Closed pipe returned failure, original disposition retained\n")
  return
end
for _,mode in ipairs({"ok","write","flush","throw"}) do
  local writes=0
  local s={writer={
    write=function(_,text,newline)
      writes=writes+1
      assert(text=="test" and newline=="\n")
      if mode=="throw" then error("writer") end
      if mode=="write" then return nil,"error" end
      return true
    end,
    flush=function() if mode=="flush" then return nil,"error" end return true end}}
  stats.stratum_connected=true
  assert(send(s,"test")== (mode=="ok"))
  if mode~="ok" then
    assert(s.failure_at==200 and not stats.stratum_connected and not send(s,"test"))
    assert(writes==1)
  end
  assert(before==disposition())
end
local due=assert(loadstring("local st,fan_now=...\n"..part("    local retry_due = true","    local no_stratum_bytes").."return retry_due"))
local failed={write_failed=true,failure_at=200}
local function test(at) return due(failed,function() return at end) end
assert(not test(204) and not test(nil) and not test(220) and not test(224) and test(225))
local reconnect=part('        if obj.method == "client.reconnect" then','        elseif obj.method == "mining.ping"')
local pending=part("  local pending_submit = {}","  local st = nil")
local run=assert(loadstring(pending..[[
local count=0
local function connect_stratum() count=count+1; abandon_pending() end
for _,obj in ipairs({{method="client.reconnect"},{method="job"}}) do
]]..reconnect..[[
        else error("prior connection crossed the boundary") end
end
return count
]]))
assert(run()==1 and stats.submit_abandoned==2 and stats.submit_pending==0)
print("Write, flush, exception, reconnect boundary and pending checks passed")
