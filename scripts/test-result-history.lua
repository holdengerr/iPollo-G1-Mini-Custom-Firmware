local path = "src/miner/custom-grin-miner.lua"
assert(loadfile(path))
local file = assert(io.open(path, "rb"))
local source = file:read("*a")
file:close()
stats = {}
local helper = assert(source:match("(local function result_history%(%).-)local function main"))
local observe, submit = assert(loadstring(helper .. "return result_history()"))()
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
local adj = stats.adjacent_suppressed_vs_previous
observe(f,true,false)
observe(f,true,true)
f[184]=0
observe(f,true,true)
f[180]=180
observe(f,false)
observe(f,true,true)
f[5]=0
observe(f,true,true)
assert(adj.body==1 and adj.nonce_proof==1 and adj.proof_changed==1 and adj.nonce_changed==1 and adj.missing==0)
local entry = submit(f,nil,true)
f[181]=42
submit(f,entry,false)
f[13]=0
submit(f,entry,false)
for i=1,12 do submit(f,nil,true) end
assert(type(entry)=="number" and entry==1)
submit(f,entry,false)
local repeat_counts = stats.submit_key_proof_comparison
assert(repeat_counts.same==1 and repeat_counts.changed==1 and repeat_counts.unavailable==1)
local fresh = assert(loadstring(helper .. "return result_history()"))()
fresh(f,true,true)
assert(stats.adjacent_suppressed_vs_previous.missing==1)
print("Result history, eviction and adjacent suppression comparisons passed")
