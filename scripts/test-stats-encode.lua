-- Run from the repository root under Lua 5.1 with luci.json.
local f=assert(io.open("src/miner/custom-grin-miner.lua","rb"))
local source=f:read("*a"):gsub("\r\n","\n")
f:close()
local body=assert(source:match("(local function encode_stats%(stats, encode%).-\nend)\n"))
local encode_stats=assert(loadstring(body.."\nreturn encode_stats"))()
local json=require "luci.json"
local function check(row,expected,encode)
  row.stats_payload_bytes=0
  local n=#encode(row)
  row.stats_payload_bytes=n
  local old=encode(row)
  local calls=0
  local function counted(t)
    calls=calls+1
    return encode(t)
  end
  local candidate=encode_stats(row,counted)
  assert(old==candidate and row.stats_payload_bytes==n and calls==expected)
end
for _,size in ipairs({0,1,9,80,999,16384}) do
  check({a=string.rep("z",size),b=false,errors={{text='"stats_payload_bytes":0'}}},1,json.encode)
end
check({nested={stats_payload_bytes=0}},2,json.encode)
check({a=1},2,function(t) return '{"stats_payload_bytes": '..t.stats_payload_bytes..',"a":1}' end)
print("stats byte equality, escaped text, nested duplicate and fallback passed")
