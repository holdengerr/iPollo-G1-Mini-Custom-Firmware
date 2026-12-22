-- From the repository root run lua5.1 tests/adjacent-observation.lua
-- Compile the reader and execute only diagnostic helpers with fake inputs.
local path = "src/miner/custom-grin-miner.lua"
assert(loadfile(path))
local file = assert(io.open(path, "r"))
local text = file:read("*a")
file:close()
local function section(first, last)
  local i = assert(text:find(first, 1, true))
  local j = assert(text:find(last, i+1, true))
  return text:sub(i,j-1)
end
local helpers = section("local function merge_signature_status", "local function lookup_alias")
local bind = section("diag_state.adjacent.id = submit_id", "if job.stale_reason then")
local new = assert(loadstring([[
local function prune_diag_indexes() end
local diag_state, stats, pending_submit = ...
]] .. helpers .. [[
local function written(submit_id)
]] .. bind .. [[
end
return observe_adjacent, written, observe_reply, note_result_signature,
       update_result_signature_status, duplicate_phase_class
]]))
local state = {pool_generation=1, result_signatures={}, result_signature_order={},
               result_tail_keys={}, result_tail_key_order={}}
local stats = {duplicate_stock_tail_key_repeat=0, stock_tail_key_repeat_total=0}
for key in text:gmatch("(adjacent_observed_[%w_]+) = 0,") do stats[key] = 0 end
local pending, job = {}, {}
local observe, written, reply, record, update, classify = new(state, stats, pending)
local function frame(index)
  local t = {}
  for i=1,186 do t[i] = i == index and 1 or 0 end
  return t
end
local n = 0
local function expect(phase, bytes, mapping)
  local key = "adjacent_observed_" .. phase
  local old = assert(stats[key])
  observe(bytes, mapping, true)
  n = n+1
  assert(stats[key] == old+1, phase)
end
for _,outcome in ipairs({"accepted","rejected"}) do
  local d = {signature=outcome, stock_tail_key=outcome, at="t"}
  observe(frame(),job,false)
  pending["7"] = {}
  written("7")
  record(d,"pending",job,"7")
  expect("pending",frame(),job)
  reply({},outcome)
  expect("pending",frame(),job)
  update(d.signature,outcome)
  reply(pending["7"],outcome)
  pending["7"] = nil
  record(d,"suppressed",job,"")
  assert(state.result_signatures[d.signature].current_status == outcome)
  assert(classify(state.result_tail_keys[d.stock_tail_key].current_status) == "before_submit")
  expect(outcome,frame(),job)
  expect(outcome,frame(),job)
end
observe(frame(),job,false)
pending["7"] = {}
written("7")
pending["7"] = nil
expect("unresolved",frame(),job)
pending["7"] = {}
reply(pending["7"],"accepted")
expect("unresolved",frame(),job)
state.pool_generation = 2
expect("changed_job",frame(),job)
expect("unbound",frame(),job)
expect("changed_job",frame(),{})
observe(frame(),nil,false)
expect("unbound",frame(),nil)
for i=1,186 do
  observe(frame(),job,false)
  expect("changed_bytes",frame(i),job)
end
local total=0
for k,v in pairs(stats) do
  if k:find("^adjacent_observed_") then total=total+v end
end
assert(n==total and total==200)
print("PASS 200 adjacent observations including every single-byte position")
