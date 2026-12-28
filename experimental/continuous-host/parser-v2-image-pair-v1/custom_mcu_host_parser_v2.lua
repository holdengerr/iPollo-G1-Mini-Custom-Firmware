#!/usr/bin/lua
-- Separately versioned, longer-window stock-style asynchronous work host. Offline only.
-- Adds an aggregate retained stale-pool-reply raw-byte ceiling.
-- Requires exclusive UART/I2C ownership and an externally qualified health hook.
local json = require "luci.json"
local tty = assert(arg[1], "tty required")
local reader = assert(arg[2], "pinned witness-read-once path required")
local proof_gate = assert(arg[3], "pinned proof_gate.arm path required")
local bounded_proof = assert(os.getenv("G1_BOUNDED_PROOF"), "pinned bounded proof supervisor required")
local health = assert(arg[4], "qualified health-check executable required")
local max_work = tonumber(arg[5] or "1024")
local max_seconds = tonumber(arg[6] or "14400")
local relay = assert(arg[7], "pinned tcp_relay.arm path required")
local bounded_reader = arg[8] -- asserted in main; selftest uses this slot for a fixture
assert(max_work and max_work == math.floor(max_work) and max_work >= 1 and max_work <= 1024, "explicit reviewed host cap below 16-bit generation rollover")
assert(max_seconds and max_seconds > 0 and max_seconds <= 14400)
local stale_raw_cap = tonumber(os.getenv("G1_STALE_REPLY_RAW_CAP_BYTES") or "32768")
assert(stale_raw_cap and stale_raw_cap == math.floor(stale_raw_cap) and
       stale_raw_cap >= 0 and stale_raw_cap <= 65536,
       "invalid stale pool reply raw-byte cap")
local ACK = string.char(0xff,0x55,5,0,0xa5,0xa5,0xbb,0x81)
local A4 = string.char(0xff,0x55,2,0,0xa4,0xa4,0xc9,0xbc)
local A4_REPLY = string.char(0xff,0x55,3,0,0xa4,0xa4,0xbf,0x08)
local function q(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end
local function run_ok(s) local x = os.execute(s); return x == 0 or x == true end
local function output(s) local p = assert(io.popen(s)); local r = p:read("*a") or ""; p:close(); return r end
local function mono()
  local f = assert(io.open("/proc/uptime")); local s = f:read("*l"); f:close()
  return math.floor(assert(tonumber((s or ""):match("^(%S+)"))) * 1000000000)
end
local event_bytes=0
local function emit(e)
  e.run_id = e.run_id or RUN_ID
  local raw=json.encode(e).."\n"
  local cap=e.event=="run_end" and 8392704 or 8388608
  assert(event_bytes+#raw<=cap,"host event log budget exceeded")
  event_bytes=event_bytes+#raw
  io.stdout:write(raw); io.stdout:flush()
end
local function hex(s) return (s:gsub(".", function(c) return string.format("%02x", c:byte()) end)) end
local function unhex(s)
  assert(type(s) == "string" and #s % 2 == 0 and not s:find("[^0-9a-fA-F]"))
  return (s:gsub("..", function(x) return string.char(assert(tonumber(x,16))) end))
end
local function bxor(a,b)
  local result,bit=0,1
  while a>0 or b>0 do
    if a%2 ~= b%2 then result=result+bit end
    a=math.floor(a/2); b=math.floor(b/2); bit=bit*2
  end
  return result
end
local function crc16(s)
  local c=0
  for i=1,#s do
    c = bxor(c,s:byte(i)*256)
    for _=1,8 do c = c >= 32768 and bxor((c*2)%65536,0x1021) or (c*2 % 65536) end
  end
  return c
end
local function frame_ok(s, cmd, n)
  if #s ~= n or s:sub(1,3) ~= string.char(0xff,0x55,cmd) then return false end
  local c=crc16(s:sub(3,-3)); return s:byte(-2)*256+s:byte(-1) == c
end
local function bcd_word_ok(hi,lo)
  for _,b in ipairs({hi,lo}) do
    if not b or math.floor(b/16)>9 or b%16>9 then return false end
  end
  return true
end
local function sha(path)
  local h = output("sha256sum " .. q(path) .. " 2>/dev/null"):match("^([0-9a-f]+)")
  assert(h and #h == 64, "hash unavailable")
  return h
end
local ledger_supervisor
local function ledger_call(helper,path,...)
  local command=q(assert(ledger_supervisor)).." 2000 256 "..q(helper).." "..q(path)
  for _,item in ipairs({...}) do command=command.." "..q(item) end
  -- The suffix makes the native exit observable on ARM Lua 5.1 even when
  -- io.popen:close() does not report a useful process status.
  local diagnostic=q(assert(RUN_DIR).."/ledger-supervisor.last")
  local pipe=assert(io.popen("umask 077; "..command.." 2>"..diagnostic..
                              "; rc=$?; printf '\\nG1_LEDGER_EXIT=%s\\n' \"$rc\""))
  local raw=pipe:read("*a") or ""; pipe:close()
  assert(#raw<=256,"ledger output budget")
  local body,rc=raw:match("^(.-)\nG1_LEDGER_EXIT=(%d+)\n$")
  if rc~="0" then
    local f=io.open(RUN_DIR.."/ledger-supervisor.last","rb")
    local detail=f and (f:read(160) or "") or ""
    if f then f:close() end
    assert(detail:match("^ledger_supervisor=[a-z_]+") and #detail<=160,
           "durable ledger exit "..tostring(rc).."; delivery state unknown")
    error("durable ledger exit "..tostring(rc).." "..detail.."; delivery state unknown")
  end
  return (body:gsub("\n$",""))
end
local function clean_submit_reply(obj,id)
  if type(obj)~="table" or tostring(obj.id or "")~=id then return nil end
  for key in pairs(obj) do
    if key~="id" and key~="result" and key~="error" and
       key~="jsonrpc" and key~="method" then return nil end
  end
  if type(obj.error)=="table" then
    if obj.result~=nil and obj.result~=json.null then return nil end
    if obj.jsonrpc~=nil and obj.jsonrpc~="2.0" then return nil end
    if obj.method~=nil and obj.method~="submit" then return nil end
    for key in pairs(obj.error) do
      if key~="code" and key~="message" then return nil end
    end
    if obj.error.code==-32503 and obj.error.message=="Solution submitted too late" then
      return "stale-32503"
    end
    return nil
  end
  if obj.error~=nil and obj.error~=json.null then return nil end
  if obj.result=="ok" then
    if obj.jsonrpc~=nil and obj.jsonrpc~="2.0" then return nil end
    if obj.method~=nil and obj.method~="submit" then return nil end
    return "ok-null"
  end
  if obj.jsonrpc~=nil or obj.method~=nil then return nil end
  if obj.result==false then return "false-null" end
  return nil
end
local function file(path, bytes)
  local f=assert(io.open(path,"wb")); assert(f:write(bytes)); assert(f:close())
end
local function append(path, bytes)
  local f=assert(io.open(path,"ab")); assert(f:write(bytes)); assert(f:close())
end
local function atomic_file(path, bytes)
  local temporary=path..".tmp"
  file(temporary,bytes)
  assert(run_ok("chmod 600 " .. q(temporary)),"private receipt chmod failed")
  assert(os.rename(temporary,path))
end
local function safe_success_raw(line,id)
  -- The decoded table alone cannot rule out duplicate JSON keys whose earlier
  -- value contained arbitrary server text. Store raw bytes only for this small
  -- exact lexical envelope; all other accepted replies remain metadata-only.
  if type(id)~="string" or not id:match("^[1-9]%d*$") or #id>8 or
     type(line)~="string" or #line>512 or line:find("%c") or
     line:find("\\",1,true) then return nil end
  local body=line:match("^%s*{%s*(.-)%s*}%s*$")
  if not body or body=="" or body:match("^%s*,") or
     body:match(",%s*,") or body:match(",%s*$") then return nil end
  local seen={}
  for part in body:gmatch("[^,]+") do
    local key,value=part:match('^%s*"([%a]+)"%s*:%s*(.-)%s*$')
    if not key or seen[key] then return nil end
    if key=="id" then
      if value~='"'..id..'"' and value~=id then return nil end
    elseif key=="result" then
      if value~='"ok"' then return nil end
    elseif key=="error" then
      if value~="null" then return nil end
    elseif key=="jsonrpc" then
      if value~='"2.0"' then return nil end
    elseif key=="method" then
      if value~='"submit"' then return nil end
    else return nil end
    seen[key]=true
  end
  if not seen.id or not seen.result then return nil end
  return "id_match_result_ok_error_"..(seen.error and "null" or "absent")..
         "_jsonrpc_"..(seen.jsonrpc and "present" or "absent")..
         "_method_"..(seen.method and "present" or "absent")
end
local function health_ok() return run_ok(q(health) .. " runtime >/dev/null 2>&1") end
local witness_count=0; local archived_witness_bytes=0
local function witness(boot,purpose)
  witness_count=witness_count+1
  assert(witness_count<=1536,"witness read budget exceeded")
  local path=RUN_DIR .. "/witness-" .. string.format("%03d",witness_count) .. ".txt"
  local native_status=os.execute(q(bounded_reader) .. " " .. q(reader) .. " " .. q(boot) .. " " .. q(path) .. " 1500")
  local ok=native_status==0 or native_status==true
  local f=assert(io.open(path,"rb")); local raw=f:read("*a") or ""; f:close()
  assert(#raw<=2048,"witness transcript unexpectedly large")
  local word=raw:match("witness_read_value register=0x4f000208 value=0x([0-9a-fA-F]+)")
  local numeric=word and tonumber(word,16) or nil
  local archive=not ok or not numeric or
                (numeric>=0x4dc10000 and numeric<=0x4dc1ffff)
  if archive then
    local header=string.format("G1_WITNESS_RAW_V1 sample=%d status=%s bytes=%d\n",
                               witness_count,tostring(native_status),#raw)
    archived_witness_bytes=archived_witness_bytes+#header+#raw+1
    assert(archived_witness_bytes<=262144,"raw witness ledger budget exceeded")
    append(RUN_DIR.."/witness.selected.raw",header..raw.."\n")
  end
  assert(os.remove(path),"temporary witness transcript removal failed")
  emit({event="witness_read",monotonic_ns=mono(),sample=witness_count,
        purpose=purpose,
        value_hex=word,reader_exit_ok=ok,reader_native_status=native_status,
        transcript_ledger=archive and "witness.selected.raw" or nil,
        transcript_bytes=#raw})
  assert(ok,"witness reader failed or timed out; transcript preserved")
  return numeric
end
-- V7 may publish a rescued-progress timer witness while still waiting for
-- CMD05. These are observation states, never receive-ready permits.
local function v7_ack_pending_marker(word, prior_generation)
  if not word or prior_generation < 1 or prior_generation > 240 then return nil end
  if prior_generation <= 15 and math.floor(word / 65536) == 0x4dd7 then
    local phase = math.floor(word / 4096) % 4
    local generation = math.floor(word / 256) % 16
    local count = word % 256 + (math.floor(word / 16384) % 4) * 256
    if phase == 2 and generation == prior_generation and count >= 1 and count <= 1023 then
      return "legacy_rescued_ack_pending"
    end
  end
  if math.floor(word / 16777216) == 0x4e then
    local progress = math.floor(word / 4194304) % 4
    local phase = math.floor(word / 1048576) % 4
    local generation = math.floor(word / 4096) % 128
    local count = word % 4096
    if progress == 3 and phase == 2 and generation == prior_generation and
       count >= 1 and count <= 4095 and (prior_generation >= 16 or count > 1023) then
      return "extended_rescued_ack_pending"
    end
  end
  local prefix=math.floor(word / 16777216)
  if prefix>=0x50 and prefix<=0x52 then
    local progress=math.floor(word / 4194304) % 4
    local phase=math.floor(word / 1048576) % 4
    local generation=math.floor(word / 4096) % 256
    local count=(prefix-0x50)*4096 + word%4096
    if progress==3 and phase==2 and generation==prior_generation and
       count>=1 and count<=8192 and (generation>127 or count>4095) then
      return "hour_rescued_ack_pending"
    end
  end
  return nil
end
-- Extended ARM contract. Rescue overlay occupies bits 8-9 only for ARM 2..255.
-- ARM(256+) carries the complete generation in bits 0..15 and no rescue count.
local function decode_arm(word, expected_arm)
  if type(word)~="number" or word<0 or word>4294967295 or
     expected_arm<1 or expected_arm>1025 or math.floor(word/65536)~=0x4dc1 then return nil end
  if expected_arm<=255 then
    if word%256~=expected_arm or math.floor(word/1024)%64~=0 then return nil end
    return {generation=expected_arm, count=math.floor(word/256)%4, observed=true}
  end
  if word%65536~=expected_arm then return nil end
  return {generation=expected_arm, count=nil, observed=false}
end
local function record_rescue_receipt(generation, arm)
  local observed=arm and arm.observed or false
  local count=observed and arm.count or nil
  local label=count and (count==0 and "observed_zero" or ("count_"..count)) or "unobserved"
  append(RUN_DIR.."/rescue.receipts",
         string.format("generation=%d\tcount=%s\tobserved=%s\tns=%.0f\n",
                       generation,tostring(count or "unobserved"),tostring(observed),mono()))
  emit({event="rescue_receipt",monotonic_ns=mono(),generation_id=generation,
        count=count or json.null,observed=observed,label=label})
end
-- The prior-result ACK gate accepts all encoded progress classes. Phase and
-- full generation identify ACK_PENDING; a rescue is not a prerequisite.
local function prior_ack_pending_marker(word, generation)
  if not word or generation<1 or generation>1024 then return nil end
  if generation>=241 then
    if word==0x4de10000+generation then return "full_generation_ack_pending" end
    return nil
  end
  local prefix16=math.floor(word/65536)
  if generation<=15 and prefix16>=0x4dd4 and prefix16<=0x4dd7 then
    local phase=math.floor(word/4096)%4
    local encoded=math.floor(word/256)%16
    local count=word%256+(math.floor(word/16384)%4)*256
    if phase==2 and encoded==generation and count>=1 and count<=1023 then
      return "legacy_ack_pending" end
  end
  local prefix8=math.floor(word/16777216)
  if prefix8==0x4e then
    local phase=math.floor(word/1048576)%4
    local encoded=math.floor(word/4096)%128
    local count=word%4096
    if phase==2 and encoded==generation and count>=1 and count<=4095 and
       (generation>=16 or count>1023) then return "extended_ack_pending" end
  end
  if prefix8>=0x50 and prefix8<=0x52 then
    local phase=math.floor(word/1048576)%4
    local encoded=math.floor(word/4096)%256
    local count=(prefix8-0x50)*4096+word%4096
    if phase==2 and encoded==generation and count>=1 and count<=8192 and
       (generation>127 or count>4095) then return "hour_ack_pending" end
  end
  return nil
end
local function pool_config()
  local f=assert(io.open(assert(os.getenv("G1_POOL_CONFIG_JSON"),"private G1_POOL_CONFIG_JSON required"),"rb"))
  local raw=f:read("*a"); f:close()
  local ok, cfg=pcall(json.decode,raw)
  assert(ok and cfg and cfg.url and cfg.user, "pool config unavailable")
  local host,port=tostring(cfg.url):match("^[%w%+%-]+://([^:/]+):?(%d*)")
  if not host then host,port=tostring(cfg.url):match("^([^:/]+):?(%d*)") end
  assert(host and host:match("^[%w%.%-]+$") and port:match("^%d*$"))
  return cfg,host,tonumber(port ~= "" and port or "3030")
end
local function connect_pool(cfg,host,port)
  local base=assert(RUN_DIR,"private run directory required").."/pool-relay"
  local inf,outf,pidf=base..".in",base..".out",base..".pid"
  assert(run_ok("mkfifo " .. q(inf)))
  file(outf,"")
  assert(run_ok("(" .. q(relay) .. " " .. q(host) .. " " .. tostring(port) .. " < " .. q(inf) .. " >> " .. q(outf) .. " 2>/dev/null & echo $! > " .. q(pidf) .. ")"))
  local writer=assert(io.open(inf,"w"))
  local st={writer=writer,outf=outf,pidf=pidf,inf=inf,offset=0,partial="",nextid=1}
  local function send(method,params)
    local id=tostring(st.nextid); st.nextid=st.nextid+1
    assert(writer:write(json.encode({jsonrpc="2.0",method=method,id=id,params=params}),"\n"))
    assert(writer:flush()); return id
  end
  st.send=send
  st.login_id=send("login",{login=cfg.user,pass=cfg.password or "x",agent="g1-custom-mcu-host/0.1"})
  st.logged_in=false
  st.template_id=tostring(st.nextid); st.nextid=st.nextid+1
  assert(writer:write('{"jsonrpc":"2.0","method":"getjobtemplate","id":"' .. st.template_id .. '","params":null}\n'))
  assert(writer:flush())
  return st
end
local function poll_pool(st)
  local f=assert(io.open(st.outf,"rb")); f:seek("set",st.offset)
  local data=st.partial .. (f:read("*a") or ""); st.offset=f:seek(); f:close()
  local lines={}; st.partial=""
  while true do local p=data:find("\n",1,true); if not p then break end
    lines[#lines+1]=data:sub(1,p-1); data=data:sub(p+1) end
  st.partial=data; return lines
end
local function pool_job(j)
  if type(j) ~= "table" or type(j.pre_pow) ~= "string" or #j.pre_pow ~= 476 or
     j.pre_pow:find("[^0-9a-fA-F]") then return nil end
  local d=tonumber(j.difficulty)
  if not d or d < 1 or d > 4294967295 or d ~= math.floor(d) then return nil end
  local id=tonumber(j.job_id); local height=tonumber(j.height)
  if not id or not height or id < 0 or height < 0 or id ~= math.floor(id) or height ~= math.floor(height) then return nil end
  return {prepow=unhex(j.pre_pow),difficulty=d,difficulty_text=string.format("%.0f",d),job_id=id,height=height}
end
local function same_job(a,b)
  return a and b and a.job_id==b.job_id and a.height==b.height and
         a.difficulty==b.difficulty and a.prepow==b.prepow
end
local function random_seed()
  local f=assert(io.open("/dev/urandom","rb")); local s=assert(f:read(8)); f:close()
  -- Recovered stock lane-one transformation; this version changes only seed lane.
  local b=s:byte(3)
  return s:sub(1,2) .. string.char(math.floor(b/64)*64 + (b%16) + 16,0) .. s:sub(5,8)
end
local function work_frame(job)
  local seed=random_seed()
  -- Stock host and Stage E use a fixed hardware trailer of one. Pool job
  -- difficulty remains an independent exact value for accounting.
  local body=string.char(0,0)..job.prepow..seed..string.char(0,0,0,0,0,0,0,1)
  local c=crc16(body)
  return string.char(0xff,0x55)..body..string.char(math.floor(c/256),c%256)
end
local function result_json(id,job,result)
  local nonce="0"; for i=5,12 do
    local carry=result:byte(i); local digits={}
    for j=#nonce,1,-1 do local n=tonumber(nonce:sub(j,j))*256+carry
      digits[#digits+1]=tostring(n%10); carry=math.floor(n/10) end
    while carry>0 do digits[#digits+1]=tostring(carry%10); carry=math.floor(carry/10) end
    nonce=table.concat(digits):reverse():gsub("^0+",""); if nonce=="" then nonce="0" end
  end
  local pow={}; for i=13,180,4 do
    local n=0; for j=i,i+3 do n=n*256+result:byte(j) end
    pow[#pow+1]=tostring(n)
  end
  return string.format('{"jsonrpc":"2.0","method":"submit","id":"%s","params":{"edge_bits":32,"nonce":%s,"pow":[%s],"height":%d,"job_id":%d}}',
                       id,nonce,table.concat(pow,","),job.height,job.job_id)
end
local function cleanup(st)
  if not st then return true end
  pcall(function() st.writer:close() end)
  local marker="G1_RELAY_EXIT_V1\n"
  for attempt=1,4 do
    local f=io.open(st.outf,"rb")
    local raw=f and (f:read("*a") or "") or ""
    if f then f:close() end
    if raw:sub(-#marker)==marker then
      assert(os.remove(st.inf) and os.remove(st.outf) and os.remove(st.pidf),
             "retired relay file cleanup failed")
      return true
    end
    if attempt<4 then os.execute("sleep 1") end
  end
  emit({event="relay_retirement_unconfirmed",monotonic_ns=mono(),
        output_file=st.outf,pid_file=st.pidf})
  return false
end
-- Separately versioned asynchronous policy under offline test.
local function async_main()
  assert(bounded_reader,"bounded reader supervisor required")
  assert(tty=="/dev/ttyS1" or os.getenv("G1_HOST_OFFLINE")=="1")
  assert(max_work<=1024,"bounded async work cap is 1024")
  assert(health_ok(),"initial health gate failed")
  local boot=assert(output("cat /proc/sys/kernel/random/boot_id"):match("([0-9a-f%-]+)"))
  RUN_ID=boot.."-async-epoch-ledger1024-v1-"..tostring(os.time())
  local run_dir=assert(os.getenv("G1_RUN_DIR"),"private G1_RUN_DIR required")
  assert(run_dir:match("^/tmp/[A-Za-z0-9_/%.-]+$") and
         run_ok("test -d "..q(run_dir).." && test ! -L "..q(run_dir)))
  assert(run_ok("test -O "..q(run_dir)..
                " && test \"$(ls -ld "..q(run_dir)..
                " | awk '{print $1}')\" = drwx------"),
         "private run directory owner/mode required")
  local existing_pool_replies=output("for p in "..q(run_dir).."/pool-stale-reply-*.bin "..
       q(run_dir).."/pool-ok-reply-*.bin; do "..
       "if [ -e \"$p\" ] || [ -L \"$p\" ]; then printf x; break; fi; done; printf y")
  assert(existing_pool_replies=="y", "preexisting per-ID pool reply receipts or scan failure; aggregate budget unknown")
  RUN_DIR=run_dir
  local ledger_helper=assert(os.getenv("G1_EPOCH_LEDGER_HELPER"),"ledger helper required")
  ledger_supervisor=assert(os.getenv("G1_EPOCH_LEDGER_SUPERVISOR"),"bounded ledger supervisor required")
  local ledger_path=assert(os.getenv("G1_EPOCH_LEDGER_PATH"),"persistent ledger path required")
  local epoch_id=assert(os.getenv("G1_EPOCH_ID"),"MCU epoch identity required")
  local image_sha=assert(os.getenv("G1_EPOCH_IMAGE_SHA256"),"MCU image pin required")
  local pool_generation=assert(tonumber(os.getenv("G1_EPOCH_POOL_GENERATION")),"pool epoch required")
  assert(epoch_id:match("^[0-9a-f]+$") and #epoch_id==32 and
         image_sha=="b8ba7b2aadcd0acca46625489dd10f2c3afb6cb7cef68cebda31730786c206ff" and
         pool_generation==math.floor(pool_generation) and pool_generation>=1)
  assert(sha(ledger_helper)=="b59a1be6202f4005e42a41e1e235012c35a3be6363ae395b5c6584c674d1a883",
         "unreviewed ledger helper")
  assert(sha(ledger_supervisor)=="7b56f1532889247d5e63acb55e1bf5928f4811a35a1c34a0391fd0251436dfef",
         "unreviewed ledger supervisor")
  file(run_dir.."/ledger-boot.bin",boot)
  local boot_sha=sha(run_dir.."/ledger-boot.bin")
  local prior_status=ledger_call(ledger_helper,ledger_path,"status")
  local prior_records=tonumber(prior_status:match(" records=(%d+)"))
  local prior_observed=tonumber(prior_status:match(" arm_observed=(%d+)$"))
  assert(prior_status:match("^active=") and prior_records and prior_observed,
         "ledger status unavailable")
  assert((prior_records==1 and prior_observed==0) or prior_observed>0,
         "previous MCU epoch lacks durable final ARM observation")
  assert(ledger_call(ledger_helper,ledger_path,"begin",epoch_id,image_sha,boot_sha,tostring(pool_generation))=="ok",
         "ledger epoch begin failed")
  local start=mono(); emit({event="run_start",monotonic_ns=start,profile="async-epoch-ledger1024-v1"})
  local cfg,host,port=pool_config(); local st=connect_pool(cfg,host,port); ACTIVE_ST=st
  assert(run_ok("stty -F "..q(tty).." 4000000 raw -echo -ixon -ixoff -crtscts min 0 time 1"))
  local serial=assert(io.open(tty,"r+b")); ACTIVE_SERIAL=serial
  local uart_raw=assert(io.open(run_dir.."/uart.rx.raw","wb")); ACTIVE_UART_RAW=uart_raw
  assert(serial:write(A4)); assert(serial:flush()); file(run_dir.."/a4.enqueued.bin",A4)
  emit({event="a4_enqueued",monotonic_ns=mono(),raw_frame_hex=hex(A4)})
  local replied=false; local initial_arm=false; local rx=""; local latest=nil
  local uart_raw_bytes=0
  local tracked={}; local current=nil; local awaiting_cmd01=nil; local awaiting_arm=nil
  local awaiting_arm_since=nil
  local last_arm_read_ns=0; local last_health_ns=start
  local final_arm_word=nil
  local pending={}; local seen={}; local pool_reconnect_count=0
  local raw_ok_count=0; local raw_ok_bytes=0
  local stale_raw_bytes=0; local stale_raw_count=0
  local reissue_pending=nil; local acknowledged_prior_hash=nil; local prior_ack_attempts=0
  local function only_completed_submit_accepts(lines)
    -- This check is deliberately narrower than "no job method". A partial
    -- line, unknown ID, rejection, or ambiguous response retains the existing
    -- proof quarantine. The lines are requeued for ordinary pool processing.
    if #lines==0 or #st.partial~=0 then return false end
    local ids={}
    for _,line in ipairs(lines) do
      local ok,obj=pcall(json.decode,line)
      local id=ok and type(obj)=="table" and tostring(obj.id or "") or ""
      if not ok or type(obj)~="table" or obj.method~=nil or obj.params~=nil or
         obj.result~="ok" or obj.error~=nil and obj.error~=json.null or
         not pending[id] or ids[id] then return false end
      ids[id]=true
    end
    return true
  end
  local refresh_ns=tonumber(os.getenv("G1_NO_PROOF_REFRESH_SECONDS") or "60")*1000000000
  local grace_ns=tonumber(os.getenv("G1_SAME_HEIGHT_GRACE_SECONDS") or "30")*1000000000
  local require_distinct=os.getenv("G1_REQUIRE_DISTINCT_PREPOW")~="0"
  local min_dwell_ns=tonumber(os.getenv("G1_MIN_NO_PROOF_DWELL_SECONDS") or "20")*1000000000
  local prompt_interval_ns=tonumber(os.getenv("G1_PROMPT_HEIGHT_MIN_INTERVAL_SECONDS") or "1")*1000000000
  local prompt_max_per_minute=tonumber(os.getenv("G1_PROMPT_HEIGHT_MAX_PER_MINUTE") or "8")
  local prompt_times={}
  assert(refresh_ns>=1000000000 and refresh_ns<=60000000000 and grace_ns>=0 and grace_ns<=120000000000)
  assert(min_dwell_ns>=0 and min_dwell_ns<=60000000000)
  assert(prompt_interval_ns>=1000000000 and prompt_interval_ns<=5000000000 and
         prompt_max_per_minute>=1 and prompt_max_per_minute<=8 and
         prompt_max_per_minute==math.floor(prompt_max_per_minute))
  local function job_key(j)
    return j and (tostring(j.job_id)..":"..tostring(j.height)..":"..j.difficulty_text..":"..hex(j.prepow)) or ""
  end
  local function dispatch(j,reason)
    assert(initial_arm and not awaiting_arm and not awaiting_cmd01,"work dispatch ownership")
    assert(#tracked<max_work,"work budget exceeded")
    local frame=work_frame(j); local seed=frame:sub(243,250)
    for _,old in ipairs(tracked) do assert(seed~=old.seed,"duplicate seed") end
    local generation=#tracked+1
    local path=run_dir.."/verify-work.bin"; file(path,frame)
    local digest=sha(path)
    append(run_dir.."/cmd00.frames",frame)
    assert(serial:write(frame)); assert(serial:flush())
    local sent=mono()
    local send_receipt=table.concat({"G1_CMD00_SENT_V1",boot,tostring(generation),tostring(sent),digest}," ").."\n"
    atomic_file(run_dir.."/cmd00.sent",send_receipt)
    local w={generation=generation,pool_generation=pool_generation,job=j,frame=frame,seed=seed,
             cmd00_sha256=digest,sent_ns=sent,job_key=job_key(j),sensor_first=nil,
             opportunistic_renewal=reason=="same_job_seed_after_result"}
    tracked[#tracked+1]=w; current=w; awaiting_cmd01=w
    emit({event="work_dispatch",monotonic_ns=sent,generation_id=generation,
          pool_generation=pool_generation,pool_job_id=j.job_id,height=j.height,
          difficulty=j.difficulty_text,cmd00_sha256=digest,seed_hex=hex(seed),reason=reason})
  end
  local function validate_result(frame,w)
    local work_path=run_dir.."/verify-work.bin"
    local result_path=run_dir.."/verify-result.bin"
    file(work_path,w.frame)
    local native=os.execute(q(bounded_proof).." 5000 "..q(proof_gate).." "..q(work_path).." "..q(result_path).." >/dev/null 2>>"..q(run_dir.."/proof-failures.log"))
    assert(native==0 or native==true or native==256 or native==1,
           "proof verifier input/runtime failure")
    return native==0 or native==true
  end
  while mono()-start<max_seconds*1000000000 do
    local now=mono()
    if now-last_health_ns>=2000000000 then
      assert(health_ok(),"health gate failed"); last_health_ns=mono()
    end
    if awaiting_cmd01 then
      assert(now-(awaiting_cmd01.accept_sent_ns or awaiting_cmd01.sent_ns)<=3000000000,
             "CMD01 work acceptance timeout")
    end
    for _,p in pairs(pending) do assert(now-p.submit_ns<=15000000000,"pool response timeout") end
    local relay_exited=false
    for _,line in ipairs(poll_pool(st)) do
      if line=="G1_RELAY_EXIT_V1" then relay_exited=true
      else
      local ok,obj=pcall(json.decode,line)
      if ok and type(obj)=="table" then
        if tostring(obj.id or "")==st.login_id then
          assert(obj.result=="ok" and not obj.error,"pool login failed")
          st.logged_in=true; emit({event="pool_login",monotonic_ns=mono(),accepted=true})
        end
        local j=pool_job(obj.method=="job" and obj.params or
                         (tostring(obj.id or "")==st.template_id and obj.result or nil))
        if j then
          latest=j; emit({event="pool_job",monotonic_ns=mono(),pool_generation=pool_generation,
                          pool_job_id=j.job_id,height=j.height,difficulty=j.difficulty_text})
        end
        local id=tostring(obj.id or "")
        if pending[id] then
          local p=pending[id]
          local reply_class=assert(clean_submit_reply(obj,id),"ambiguous pool reply; delivery remains unknown")
          local stale_reply_sha=nil
          if reply_class=="stale-32503" then
            assert(id:match("^%d+$"),"stale reply submit ID shape")
            local incoming_bytes=#line+1
            if incoming_bytes>stale_raw_cap-stale_raw_bytes then
              emit({event="stale_pool_reply_capture_cap",monotonic_ns=mono(),submit_id=id,
                    saved_bytes=stale_raw_bytes,saved_count=stale_raw_count,
                    incoming_bytes=incoming_bytes,cap_bytes=stale_raw_cap})
              error("stale pool reply raw aggregate cap exceeded; delivery state unknown")
            end
            local raw_path=run_dir.."/pool-stale-reply-"..id..".bin"
            file(raw_path,line.."\n")
            stale_raw_bytes=stale_raw_bytes+incoming_bytes
            stale_raw_count=stale_raw_count+1
            stale_reply_sha=sha(raw_path)
          end
          assert(ledger_call(ledger_helper,ledger_path,"reply",epoch_id,id,reply_class)=="ok",
                 "pool reply journal failed")
          pending[id]=nil
          local accepted=reply_class=="ok-null"
          local success_raw_sha=nil; local success_raw_bytes=nil
          local success_raw_shape=nil; local success_raw_capture=nil
          if accepted then
            success_raw_shape=safe_success_raw(line,id)
            if not success_raw_shape then success_raw_capture="unsafe_shape_skipped"
            elseif raw_ok_count>=64 or raw_ok_bytes+#line+1>32768 then
              success_raw_capture="budget_exhausted"
            else
              local raw_path=run_dir.."/pool-ok-reply-"..id..".bin"
              local ok,receipt_sha=pcall(function()
                file(raw_path,line.."\n")
                return sha(raw_path)
              end)
              if ok then
                raw_ok_count=raw_ok_count+1; raw_ok_bytes=raw_ok_bytes+#line+1
                success_raw_sha=receipt_sha; success_raw_bytes=#line+1
                success_raw_capture="private_bounded"
              else success_raw_capture="write_failed_delivery_unchanged" end
            end
          end
          emit({event="pool_response",submit_id=id,pool_accepted=accepted,
                 rejection_text=accepted and "" or
                   (reply_class=="stale-32503" and "stale:-32503" or tostring(obj.result)),
                reply_class=reply_class,
                rejection_code=reply_class=="stale-32503" and -32503 or nil,
                raw_reply_sha256=success_raw_sha or stale_reply_sha,
                raw_reply_bytes=success_raw_bytes,
                raw_reply_line_bytes=accepted and #line or nil,
                raw_reply_shape=success_raw_shape,
                raw_reply_capture=success_raw_capture,
                response_monotonic_ns=mono(),submit_monotonic_ns=p.submit_ns,
                generation_id=p.generation,pool_generation=p.pool_generation,
                pool_job_id=p.job_id,height=p.height,difficulty=p.difficulty,
                cmd00_sha256=p.work_hash,cmd04_sha256=p.result_hash,
                nonce_hex=p.nonce_hex,proof_sha256=p.proof_hash,
                proof_signature=p.signature})
        end
      end
      end
    end
    if relay_exited then
      for id,p in pairs(pending) do
        emit({event="pool_response_unobserved",monotonic_ns=mono(),submit_id=id,
              generation_id=p.generation,pool_generation=p.pool_generation,
              reason="pool_reconnect_before_response"})
      end
      assert(next(pending)==nil,"pool response unknown on reconnect; journal pending")
      assert(cleanup(st),"relay retirement unconfirmed on reconnect"); ACTIVE_ST=nil
      latest=nil
      assert(ledger_call(ledger_helper,ledger_path,"pool",epoch_id,tostring(pool_generation+1))=="ok",
             "pool epoch journal failed")
      pool_generation=pool_generation+1; pool_reconnect_count=pool_reconnect_count+1
      emit({event="pool_reconnect",monotonic_ns=mono(),pool_generation=pool_generation,
            reason="relay_exit"})
      assert(pool_reconnect_count<=16,"pool reconnect budget exceeded")
      st=connect_pool(cfg,host,port); ACTIVE_ST=st
    end
    local chunk=serial:read(256)
    if chunk and #chunk>0 then
      uart_raw_bytes=uart_raw_bytes+#chunk
      assert(uart_raw_bytes<=262144,"raw UART ledger budget exceeded")
      assert(uart_raw:write(chunk)); assert(uart_raw:flush()); rx=rx..chunk
    end
    while #rx>=8 do
      if rx:sub(1,2)~=string.char(0xff,0x55) then rx=rx:sub(2)
      else
        local cmd=rx:byte(3)
        if cmd~=1 and cmd~=3 and cmd~=4 then rx=rx:sub(2)
        else
          local need=cmd==4 and 186 or 8
          if #rx<need then break end
          local frame=rx:sub(1,need); rx=rx:sub(need+1)
          if cmd==3 and frame==A4_REPLY then
            replied=true; file(run_dir.."/a4.reply.bin",frame)
            emit({event="a4_reply",monotonic_ns=mono(),raw_frame_hex=hex(frame)})
          elseif cmd==3 then
            assert(frame_ok(frame,3,8) and frame:byte(4)==0 and
                   bcd_word_ok(frame:byte(5),frame:byte(6)),"invalid raw CMD03")
            if current and not current.sensor_first then current.sensor_first=frame end
            emit({event="sensor_status_raw",monotonic_ns=mono(),
                  generation_id=current and current.generation or 0,
                  raw_frame_hex=hex(frame),sensor0_bcd_hex=hex(frame:sub(5,6))})
          elseif cmd==1 then
            assert(frame_ok(frame,1,8) and frame:byte(4)==0 and
                   frame:sub(5,6)==string.char(0xa1,0xa1),"CMD01 reject or bad frame")
            assert(awaiting_cmd01,"unexpected CMD01 acceptance")
            local w=awaiting_cmd01; awaiting_cmd01=nil; w.accepted_ns=mono()
            assert(w.sensor_first,"CMD01 without preceding per-work CMD03")
            append(run_dir.."/cmd01.frames",frame)
            emit({event="work_accepted",monotonic_ns=w.accepted_ns,generation_id=w.generation,
                  cmd00_sha256=w.cmd00_sha256,raw_frame_hex=hex(frame)})
          elseif cmd==4 then
            assert(frame_ok(frame,4,186) and frame:byte(4)==0,"CMD04 CRC, node or length error")
            local duplicate_reacked=false
            if acknowledged_prior_hash then
              local duplicate_path=run_dir.."/verify-result.bin"
              file(duplicate_path,frame)
              if sha(duplicate_path)==acknowledged_prior_hash then
                append(run_dir.."/cmd04.frames",frame)
                emit({event="prior_cmd04_repeated_after_ack",monotonic_ns=mono(),
                      awaiting_generation=reissue_pending and reissue_pending.generation or
                                          awaiting_cmd01 and awaiting_cmd01.generation or 0,
                      cmd04_sha256=acknowledged_prior_hash})
                assert(reissue_pending and awaiting_arm==reissue_pending.generation and
                       prior_ack_attempts==1,
                       "old CMD04 repeated outside pending recovery; no extra ACK")
                local prior_generation=reissue_pending.generation-1
                local word=witness(boot,"prior_cmd04_repeat_ack_gate")
                assert(word==0x4dc30000+prior_generation or
                       prior_ack_pending_marker(word,prior_generation),
                       "old CMD04 repeat has no fresh prior ACK_PENDING witness; no extra ACK")
                assert(serial:write(ACK)); assert(serial:flush())
                append(run_dir.."/cmd05.frames",ACK)
                prior_ack_attempts=2; awaiting_arm_since=mono()
                emit({event="cmd05_reack_enqueued",monotonic_ns=awaiting_arm_since,
                      acknowledged_generation=prior_generation,
                      awaiting_generation=reissue_pending.generation,
                      attempt=2,cmd04_sha256=acknowledged_prior_hash,
                      raw_frame_hex=hex(ACK)})
                -- Serial byte order places both ACKs before the later CMD00 replay.
                -- Fresh ARM is still required to prove one ACK was consumed.
                duplicate_reacked=true
              end
            end
            if reissue_pending and not duplicate_reacked then
              local unexpected_path=run_dir.."/verify-result.bin"
              file(unexpected_path,frame); append(run_dir.."/cmd04.frames",frame)
              emit({event="different_cmd04_during_recovery",monotonic_ns=mono(),
                    awaiting_generation=reissue_pending.generation,
                    cmd04_sha256=sha(unexpected_path)})
              error("different CMD04 during recovery; no tokenless ACK")
            end
            if not duplicate_reacked then
            if awaiting_cmd01 then
              -- A prior result can race a new CMD00. Preserve and qualify its
              -- provenance before any ACK; do not call it the pending work's proof.
              local pending_generation=awaiting_cmd01.generation
              local prior=tracked[#tracked-1]
              local result_path=run_dir.."/verify-result.bin"
              file(result_path,frame); append(run_dir.."/cmd04.frames",frame)
              local result_hash=sha(result_path)
              local verified=false; local duplicate=false; local prior_generation=0
              if prior and prior.generation+1==pending_generation then
                local matched=0; local sole_match=nil; local begin=mono()
                for _,candidate in ipairs(tracked) do
                  if validate_result(frame,candidate) then
                    matched=matched+1; sole_match=candidate
                  end
                  assert(mono()-begin<=15000000000,
                         "prior CMD04 uniqueness validation wall bound exceeded; no ACK")
                end
                verified=matched==1 and sole_match==prior
                if verified then
                  verified=prior.sensor_first and
                           frame:sub(181,182)==prior.sensor_first:sub(5,6) and
                           frame:sub(183,184)==string.char(0,0)
                end
                if verified then
                  prior_generation=prior.generation
                  local signature_path=run_dir.."/verify-identity.bin"
                  file(signature_path,frame:sub(5,180))
                  duplicate=seen[sha(signature_path)]==true
                end
              end
              emit({event="prior_cmd04_during_cmd01",monotonic_ns=mono(),
                    awaiting_generation=pending_generation,
                    matched_generation=prior_generation,exact_verified=verified,
                    duplicate=duplicate,cmd04_sha256=result_hash})
              assert(verified and not duplicate,
                     "prior CMD04 during CMD01 wait not uniquely attributable; no ACK")
              local word=witness(boot,"prior_cmd04_ack_gate")
              assert(word==0x4dc30000+prior_generation or
                     prior_ack_pending_marker(word,prior_generation),
                     "prior CMD04 witness not ACK_PENDING for matched generation; no ACK")
              assert(serial:write(ACK)); assert(serial:flush())
              append(run_dir.."/cmd05.frames",ACK)
              emit({event="cmd05_enqueued",monotonic_ns=mono(),
                    acknowledged_generation=prior_generation,
                    awaiting_generation=pending_generation,
                    cmd04_sha256=result_hash,raw_frame_hex=hex(ACK)})
              acknowledged_prior_hash=result_hash
              prior_ack_attempts=1
              reissue_pending=awaiting_cmd01
              current=nil; awaiting_cmd01=nil
              awaiting_arm=pending_generation; awaiting_arm_since=mono()
              emit({event="prior_cmd04_recovery_wait_arm",monotonic_ns=awaiting_arm_since,
                    acknowledged_generation=prior_generation,
                    awaiting_generation=pending_generation,cmd04_sha256=result_hash})
            else
            assert(serial:write(ACK)); assert(serial:flush())
            local ack_ns=mono(); append(run_dir.."/cmd05.frames",ACK)
            emit({event="cmd05_enqueued",monotonic_ns=ack_ns,current_generation=current and current.generation or 0,
                  raw_frame_hex=hex(ACK)})
            assert(current and not awaiting_cmd01,"CMD04 arrived without accepted current work; ACK queued, proof quarantined")
            current.ack_enqueued_ns=ack_ns
            local result_path=run_dir.."/verify-result.bin"; file(result_path,frame)
            append(run_dir.."/cmd04.frames",frame)
            local result_hash=sha(result_path)
            local match={}
            local checked=0; local first_recent=math.max(1,#tracked-15)
            local validation_begin=mono()
            for i,w in ipairs(tracked) do
              local eligible=latest and w.pool_generation==pool_generation and
                  w.job.height==latest.height and
                  (w.job_key==job_key(latest) or mono()-w.sent_ns<=grace_ns)
              if i>=first_recent or eligible then
                checked=checked+1
                if validate_result(frame,w) then match[#match+1]=w end
                assert(mono()-validation_begin<=15000000000,"proof validation wall bound exceeded")
              end
            end
            local validation_ns=mono()-validation_begin
            local prior_pool_offset=st.offset
            local deferred_pool_lines=poll_pool(st)
            local pool_activity=st.offset>prior_pool_offset or #deferred_pool_lines>0
            if pool_activity and only_completed_submit_accepts(deferred_pool_lines) then
              pool_activity=false
              emit({event="submit_responses_deferred_during_validation",
                    monotonic_ns=mono(),response_count=#deferred_pool_lines})
            end
            if #deferred_pool_lines>0 then
              st.partial=table.concat(deferred_pool_lines,"\n").."\n"..st.partial
            end
            local proof_path=run_dir.."/verify-proof.bin"; file(proof_path,frame:sub(13,180))
            local proof_hash=sha(proof_path)
            local signature_path=run_dir.."/verify-identity.bin"; file(signature_path,frame:sub(5,180))
            local signature=sha(signature_path)
            emit({event="proof_candidates",monotonic_ns=mono(),current_generation=current.generation,
                  checked_work_count=checked,validation_ns=validation_ns,
                  pool_activity_during_validation=pool_activity,
                  matched_generations=(function() local t={} for _,w in ipairs(match) do t[#t+1]=w.generation end return t end)(),
                  cmd04_sha256=result_hash,proof_sha256=proof_hash})
            local chosen=#match==1 and match[1] or nil
            local reason=nil
            if not chosen then reason=#match==0 and "no_exact_match" or "ambiguous_generation"
            elseif not chosen.sensor_first or
                   frame:sub(181,182)~=chosen.sensor_first:sub(5,6) or
                   frame:sub(183,184)~=string.char(0,0) then
              reason="matched_work_telemetry_mismatch"
            elseif pool_activity then reason="pool_activity_during_validation"
            elseif chosen.pool_generation~=pool_generation then reason="pool_generation_changed"
            elseif not latest or chosen.job.height~=latest.height then reason="stale_height"
            elseif chosen.job_key~=job_key(latest) and mono()-chosen.sent_ns>grace_ns then
              reason="same_height_grace_expired" end
            if seen[signature] then reason="duplicate_result" end
            if reason then
              emit({event="result_quarantined",monotonic_ns=mono(),reason=reason,
                    current_generation=current.generation,cmd04_sha256=result_hash})
            else
              file(run_dir.."/verify-job-key.bin",chosen.job_key)
              local job_hash=sha(run_dir.."/verify-job-key.bin")
              local reserved=ledger_call(ledger_helper,ledger_path,"reserve",epoch_id,
                                         tostring(chosen.generation),tostring(chosen.pool_generation),
                                         "exact-verified",job_hash,chosen.cmd00_sha256,signature)
              local id=assert(reserved:match("^submit_id=(%d+)$"),"durable reservation receipt missing")
              seen[signature]=true
              local raw=result_json(id,chosen.job,frame); local submit_ns=mono()
              assert(st.writer:write(raw,"\n")); assert(st.writer:flush())
              local p={submit_ns=submit_ns,generation=chosen.generation,pool_generation=chosen.pool_generation,
                       job_id=chosen.job.job_id,height=chosen.job.height,
                       difficulty=chosen.job.difficulty_text,work_hash=chosen.cmd00_sha256,
                       result_hash=result_hash,nonce_hex=hex(frame:sub(5,12)),
                       proof_hash=proof_hash,signature=signature}; pending[id]=p
              emit({event="pool_submit",monotonic_ns=submit_ns,submit_id=id,
                    submit_monotonic_ns=submit_ns,generation_id=p.generation,
                    pool_generation=p.pool_generation,pool_job_id=p.job_id,height=p.height,
                    difficulty=p.difficulty,cmd00_sha256=p.work_hash,cmd04_sha256=p.result_hash,
                    nonce_hex=p.nonce_hex,proof_sha256=p.proof_hash,proof_signature=p.signature})
            end
            current=nil; awaiting_arm=#tracked+1; awaiting_arm_since=mono()
            end
            end
          end
        end
      end
    end
    now=mono()
    if replied and not initial_arm and now-last_arm_read_ns>=500000000 then
      last_arm_read_ns=now; local word=witness(boot,"initial_arm")
      if word==0x4dc10001 then initial_arm=true
      elseif word and word~=0x5f3eb671 and word~=0x4db5e101 and word~=0x4db5e102 then
        error(string.format("unexpected first ARM witness 0x%08x",word)) end
    end
    if awaiting_arm and now-last_arm_read_ns>=500000000 then
      assert(now-awaiting_arm_since<=3000000000,"next ARM timeout")
      last_arm_read_ns=now; local word=witness(boot,"next_arm")
      local arm=decode_arm(word,awaiting_arm)
      if arm then
        local prior_gen=awaiting_arm-1
        local final_window_arm=(#tracked==max_work and not reissue_pending)
        awaiting_arm=nil; awaiting_arm_since=nil
        record_rescue_receipt(prior_gen,arm)
        if final_window_arm then
          final_arm_word=word
          emit({event="final_window_arm_observed",monotonic_ns=mono(),
                completed_generation=prior_gen,arm_generation=arm.generation,
                witness_value_hex=string.format("%08x",word)})
        end
        if reissue_pending then
          local w=reissue_pending
          assert(w.generation==#tracked and w.pool_generation==pool_generation and
                 latest and w.job_key==job_key(latest),
                 "pending work no longer pool-eligible after prior ACK")
          assert(#rx==0,"pending serial bytes before byte-identical reissue")
          assert(serial:write(w.frame)); assert(serial:flush())
          local retry_ns=mono()
          append(run_dir.."/cmd00.reissue.frames",w.frame)
          append(run_dir.."/cmd00.reissue.sent",
                 table.concat({"G1_CMD00_REISSUED_V1",boot,tostring(w.generation),
                               tostring(retry_ns),w.cmd00_sha256}," ").."\n")
          w.accept_sent_ns=retry_ns
          current=w; awaiting_cmd01=w; reissue_pending=nil
          emit({event="work_reissued",monotonic_ns=retry_ns,
                generation_id=w.generation,attempt=2,
                cmd00_sha256=w.cmd00_sha256,pool_generation=w.pool_generation,
                pool_job_id=w.job.job_id,height=w.job.height})
        end
      elseif prior_ack_pending_marker(word,awaiting_arm-1) then
        emit({event="post_ack_marker_wait",monotonic_ns=mono(),
              prior_generation=awaiting_arm-1,value_hex=string.format("%08x",word),
              marker_class=prior_ack_pending_marker(word,awaiting_arm-1)})
      elseif word and word~=0x4dc40000+(awaiting_arm-1) and
             word~=0x4dc30000+(awaiting_arm-1) and
             word~=0x4dc20000+(awaiting_arm-1) and
             word~=0x4dc10000+(awaiting_arm-1) and
             not decode_arm(word,awaiting_arm-1) then
        error(string.format("unexpected next ARM witness 0x%08x",word)) end
    end
    if initial_arm and st.logged_in and latest and not awaiting_cmd01 and not awaiting_arm and
       #tracked<max_work then
      local prior=tracked[#tracked]
      local distinct_ok=not require_distinct or not prior or latest.prepow~=prior.job.prepow
      -- A clean pool reconnect can repeat the complete job while an old-session
      -- work is still running. Its proofs are ineligible in the new pool epoch;
      -- replace it with a new seed after the new session is logged in.
      local active_reconnected_same_job=current and
          current.pool_generation<pool_generation and
          current.job_key==job_key(latest) and next(pending)==nil and #rx==0
      if not current then
        local same_job=prior and prior.pool_generation==pool_generation and
                       prior.job_key==job_key(latest)
        local reconnected_same_job=prior and prior.pool_generation<pool_generation and
            prior.job_key==job_key(latest) and prior.ack_enqueued_ns and
            next(pending)==nil and #rx==0
        if distinct_ok or same_job or reconnected_same_job then
          dispatch(latest,reconnected_same_job and "same_job_seed_after_reconnect" or
                          (same_job and "same_job_seed_after_result" or "initial_or_post_result"))
        end
      elseif active_reconnected_same_job then
        dispatch(latest,"same_job_seed_after_active_reconnect")
      elseif distinct_ok then
        if current.job_key~=job_key(latest) then
          local normal_ready=now-current.sent_ns>=min_dwell_ns
          local prompt_height=current.pool_generation==pool_generation and
                              latest.height>current.job.height and not normal_ready
          if prompt_height then
            while #prompt_times>0 and now-prompt_times[1]>=60000000000 do
              table.remove(prompt_times,1)
            end
          end
          local prior_prompt=prompt_times[#prompt_times]
          local prompt_ready=prompt_height and
                             now-current.sent_ns>=prompt_interval_ns and
                             #prompt_times<prompt_max_per_minute and
                             (not prior_prompt or now-prior_prompt>=prompt_interval_ns)
          if prompt_ready then
            prompt_times[#prompt_times+1]=now
            dispatch(latest,"new_height_prompt")
          elseif normal_ready then dispatch(latest,"changed_job") end
        elseif now-current.sent_ns>=refresh_ns then dispatch(latest,"no_proof_refresh") end
      end
    end
    if #tracked>=max_work and not current and not reissue_pending and
       not awaiting_arm and next(pending)==nil then break end
  end
  assert(#tracked>=max_work and not current and not awaiting_arm and
         next(pending)==nil,"bounded_window_expired")
  assert(not awaiting_cmd01 and #rx==0 and #st.partial==0 and final_arm_word,
         "unsettled host state at final ARM observation")
  uart_raw:close(); ACTIVE_UART_RAW=nil; serial:close(); ACTIVE_SERIAL=nil
  assert(cleanup(st),"relay retirement unconfirmed at run end"); ACTIVE_ST=nil
  assert(ledger_call(ledger_helper,ledger_path,"observe",epoch_id,tostring(max_work+1),
                     string.format("%08x",final_arm_word))=="ok",
         "durable final ARM observation failed")
  emit({event="final_arm_observation_committed",monotonic_ns=mono(),
        arm_generation=max_work+1,witness_value_hex=string.format("%08x",final_arm_word)})
  emit({event="run_end",monotonic_ns=mono(),wall_watts=json.null})
end
local ok,err=pcall(async_main)
if not ok then
  if ACTIVE_SERIAL then pcall(function() ACTIVE_SERIAL:close() end) end
  if ACTIVE_UART_RAW then pcall(function() ACTIVE_UART_RAW:close() end) end
  if ACTIVE_ST then cleanup(ACTIVE_ST) end
  if RUN_ID then emit({event="run_end",monotonic_ns=mono(),stop_reason=tostring(err)}) end
  io.stderr:write("custom_host_stop: ",tostring(err),"\n"); os.exit(1)
end
