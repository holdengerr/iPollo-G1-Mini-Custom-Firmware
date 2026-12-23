local path = "src/miner/custom-grin-miner.lua"
assert(loadfile(path))
local file = assert(io.open(path, "rb"))
local source = file:read("*a")
file:close()
stats = {}
local helper = assert(source:match("(local function result_history%(%).-)local function main"))
local observe = assert(loadstring(helper .. "return result_history()"))()
local c = stats.bad_result_vs_prior_good
local f = {}
for i=1,186 do f[i]=i end
observe(f,false)
observe(f,true)
f[185]=0
observe(f,false)
f[181]=0
observe(f,false)
observe(f,true)
observe(f,false)
f[180]=0
observe(f,false)
f[32]=0
observe(f,false)
assert(c.unseen==2 and c.body==2 and c.nonce_proof==1 and c.prefix_only==1)
for i=1,12 do observe(f,true) end
f[32]=32
observe(f,false)
assert(c.unseen==3)
for _,v in pairs(c) do assert(type(v)=="number") end
print("Result history boundaries, priority and eviction passed")
