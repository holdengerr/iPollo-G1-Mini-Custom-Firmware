local path=assert(arg[1])
local f=assert(io.open(path,"rb")); local source=f:read("*a"); f:close()
local fragment=assert(source:match("(local function safe_success_raw.-\nend)\nlocal function health_ok"),"raw gate anchor")
local chunk=assert(loadstring(fragment.."\nreturn safe_success_raw"))
local safe=chunk()
local id="1008"
local valid={
  [[{"id":"1008","result":"ok","error":null}]],
  [[{"jsonrpc":"2.0","method":"submit","id":"1008","result":"ok"}]],
  [[{ "result" : "ok" , "id" : 1008 , "error" : null }]],
}
for _,line in ipairs(valid) do assert(safe(line,id),"valid envelope rejected") end
local invalid={
  [[{"id":"1007","result":"ok","error":null}]],
  [[{"id":"1008","result":"ok","extra":"private-password"}]],
  [[{"id":"1008","result":"private-password","result":"ok"}]],
  [[{"id":"1008","result":"ok","result":"ok"}]],
  [[{"id":"1008","result":"ok","error":{"message":"private"}}]],
  [[{"id":"1008","result":"ok",,"error":null}]],
  [[{"id":"1008","result":"ok","error":null,}]],
  [[{"id":"1008","result":"ok","error":null,"method":"job"}]],
  [[{"id":"1008","result":"ok","error":null,"jsonrpc":"1.0"}]],
  [[{"id":"1008","result":"ok","error":null,"jsonrpc":"2.0","method":"submit","method":"submit"}]],
  [[{"id":"10\u00308","result":"ok","error":null}]],
  string.rep(" ",513),
  "{\"id\":\"1008\",\"result\":\"ok\"}\t",
}
for _,line in ipairs(invalid) do assert(not safe(line,id),"unsafe envelope accepted: "..line:sub(1,48)) end
assert(not safe(valid[1],"bad-id"))
print("SAFE_RAW_LEXICAL_GATE_PASS valid="..#valid.." invalid="..#invalid)
