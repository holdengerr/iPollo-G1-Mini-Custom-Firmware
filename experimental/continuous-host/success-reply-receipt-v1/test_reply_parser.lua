local json=require "luci.json"
local path=assert(arg[1])
local f=assert(io.open(path,"rb"))
local source=f:read("*a"); f:close()
local fragment=assert(source:match("(local function clean_submit_reply.-\nend)\nlocal function file"),"parser anchor")
local chunk=assert(loadstring(fragment.."\nreturn clean_submit_reply"))
setfenv(chunk,setmetatable({json=json},{__index=_G}))
local check=chunk()

local cases={
  {"ordinary-ok",[[{"id":"1008","result":"ok","error":null}]],"ok-null"},
  {"ordinary-false",[[{"id":"1008","result":false,"error":null}]],"false-null"},
  {"stale-minimal",[[{"id":"1008","result":null,"error":{"code":-32503,"message":"Solution submitted too late"}}]],"stale-32503"},
  {"stale-source-envelope",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":null,"error":{"code":-32503,"message":"Solution submitted too late"}}]],"stale-32503"},
  {"stale-result-absent",[[{"id":"1008","error":{"code":-32503,"message":"Solution submitted too late"}}]],"stale-32503"},
  {"wrong-id",[[{"id":"1007","result":null,"error":{"code":-32503,"message":"Solution submitted too late"}}]],nil},
  {"wrong-code",[[{"id":"1008","result":null,"error":{"code":-32504,"message":"Solution submitted too late"}}]],nil},
  {"wrong-message",[[{"id":"1008","result":null,"error":{"code":-32503,"message":"different"}}]],nil},
  {"missing-message",[[{"id":"1008","result":null,"error":{"code":-32503}}]],nil},
  {"contradictory-result",[[{"id":"1008","result":"ok","error":{"code":-32503,"message":"Solution submitted too late"}}]],nil},
  {"extra-outer",[[{"id":"1008","result":null,"error":{"code":-32503,"message":"Solution submitted too late"},"extra":1}]],nil},
  {"extra-error",[[{"id":"1008","result":null,"error":{"code":-32503,"message":"Solution submitted too late","data":1}}]],nil},
  {"wrong-jsonrpc",[[{"id":"1008","jsonrpc":"1.0","result":null,"error":{"code":-32503,"message":"Solution submitted too late"}}]],nil},
  {"wrong-method",[[{"id":"1008","method":"job","result":null,"error":{"code":-32503,"message":"Solution submitted too late"}}]],nil},
  {"success-with-fixed-fields",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":"ok","error":null}]],"ok-null"},
  {"success-jsonrpc-only",[[{"id":"1008","jsonrpc":"2.0","result":"ok","error":null}]],"ok-null"},
  {"success-method-only",[[{"id":"1008","method":"submit","result":"ok","error":null}]],"ok-null"},
  {"success-error-absent",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":"ok"}]],"ok-null"},
  {"success-wrong-jsonrpc",[[{"id":"1008","jsonrpc":"1.0","method":"submit","result":"ok","error":null}]],nil},
  {"success-wrong-method",[[{"id":"1008","jsonrpc":"2.0","method":"job","result":"ok","error":null}]],nil},
  {"success-extra-outer",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":"ok","error":null,"extra":1}]],nil},
  {"success-nonnull-error",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":"ok","error":{"code":-1}}]],nil},
  {"false-with-fixed-fields",[[{"id":"1008","jsonrpc":"2.0","method":"submit","result":false,"error":null}]],nil},
}
for _,case in ipairs(cases) do
  local obj=assert(json.decode(case[2]))
  local result=check(obj,"1008")
  assert(result==case[3],case[1].." got "..tostring(result))
  io.write(case[1]," PASS\n")
end
io.write("parser_cases=",#cases," PASS\n")
