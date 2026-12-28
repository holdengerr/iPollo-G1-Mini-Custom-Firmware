-- Small stand-in for OpenWrt's luci.json, for offline tests on a normal computer. Never shipped to the miner.
local M = {}
local esc = {['"']='\\"', ["\\"]="\\\\", ["\n"]="\\n", ["\r"]="\\r", ["\t"]="\\t"}
function M.encode(v)
  local t = type(v)
  if t == "table" then
    local out = {}
    if #v > 0 then
      for i = 1, #v do out[i] = M.encode(v[i]) end
      return "[" .. table.concat(out, ",") .. "]"
    end
    for k, x in pairs(v) do out[#out + 1] = M.encode(tostring(k)) .. ":" .. M.encode(x) end
    return "{" .. table.concat(out, ",") .. "}"
  elseif t == "string" then return '"' .. v:gsub('[%c"\\]', function(c) return esc[c] or string.format("\\u%04x", c:byte()) end) .. '"'
  elseif t == "nil" then return "null" end
  return tostring(v)
end
function M.decode(s)
  local p = 1
  local value
  local function skip() p = s:find("%S", p) or #s + 1 end
  local function str()
    local out = {}
    p = p + 1
    while true do
      local c = s:sub(p, p)
      if c == "" then error("unterminated string") end
      if c == '"' then p = p + 1; return table.concat(out) end
      if c == "\\" then
        local e = s:sub(p + 1, p + 1)
        if e == "u" then
          local n = assert(tonumber(s:sub(p + 2, p + 5), 16)); assert(n < 128, "non-ASCII escape")
          out[#out + 1] = string.char(n); p = p + 6
        else
          out[#out + 1] = assert(({n="\n", r="\r", t="\t", b="\b", f="\f", ['"']='"', ["\\"]="\\", ["/"]="/"})[e]); p = p + 2
        end
      else out[#out + 1] = c; p = p + 1 end
    end
  end
  function value()
    skip()
    local c = s:sub(p, p)
    if c == "{" or c == "[" then
      local out, close = {}, c == "{" and "}" or "]"
      p = p + 1; skip()
      if s:sub(p, p) == close then p = p + 1; return out end
      while true do
        if c == "{" then
          skip(); assert(s:sub(p, p) == '"', "expected key")
          local k = str(); skip(); assert(s:sub(p, p) == ":", "expected colon"); p = p + 1
          out[k] = value()
        else out[#out + 1] = value() end
        skip()
        local d = s:sub(p, p); p = p + 1
        if d == close then return out end
        assert(d == ",", "expected comma")
      end
    elseif c == '"' then return str() end
    for lit, v in pairs({["true"]=true, ["false"]=false}) do
      if s:sub(p, p + #lit - 1) == lit then p = p + #lit; return v end
    end
    if s:sub(p, p + 3) == "null" then p = p + 4; return nil end
    local n = assert(s:match("^-?%d+%.?%d*[eE]?[+-]?%d*", p), "bad value")
    p = p + #n
    return tonumber(n)
  end
  local ok, v = pcall(value)
  if not ok then return nil, v end
  skip()
  if p <= #s then return nil, "trailing data" end
  return v
end
return M
