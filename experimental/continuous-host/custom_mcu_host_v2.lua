#!/usr/bin/lua
-- Bounded, single-owner custom-MCU host candidate. Offline build only.
-- Requires exclusive UART/I2C ownership and an externally qualified health hook.
local json = require "luci.json"
local tty = assert(arg[1], "tty required")
local reader = assert(arg[2], "pinned witness-read-once path required")
local proof_gate = assert(arg[3], "pinned proof_gate.arm path required")
local health = assert(arg[4], "qualified health-check executable required")
local max_work = tonumber(arg[5] or "2")
local max_seconds = tonumber(arg[6] or "90")
local relay = assert(arg[7], "pinned tcp_relay.arm path required")
local bounded_reader = arg[8] -- asserted in main; selftest uses this slot for a fixture
assert(max_work and max_work >= 1 and max_work <= 65534)
assert(max_seconds and max_seconds > 0 and max_seconds <= 900)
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
local function emit(e)
  e.run_id = e.run_id or RUN_ID
  io.stdout:write(json.encode(e), "\n"); io.stdout:flush()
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
local function file(path, bytes)
  local f=assert(io.open(path,"wb")); assert(f:write(bytes)); assert(f:close())
end
local function atomic_file(path, bytes)
  local temporary=path..".tmp"
  file(temporary,bytes)
  assert(run_ok("chmod 600 " .. q(temporary)),"private receipt chmod failed")
  assert(os.rename(temporary,path))
end
local function health_ok() return run_ok(q(health) .. " runtime >/dev/null 2>&1") end
local witness_count=0
local function witness(boot,purpose)
  witness_count=witness_count+1
  assert(witness_count<=64,"witness read budget exceeded")
  local path=RUN_DIR .. "/witness-" .. string.format("%03d",witness_count) .. ".txt"
  local native_status=os.execute(q(bounded_reader) .. " " .. q(reader) .. " " .. q(boot) .. " " .. q(path) .. " 500")
  local ok=native_status==0 or native_status==true
  local f=assert(io.open(path,"rb")); local raw=f:read("*a") or ""; f:close()
  local word=raw:match("witness_read_value register=0x4f000208 value=0x([0-9a-fA-F]+)")
  emit({event="witness_read",monotonic_ns=mono(),sample=witness_count,
        purpose=purpose,
        value_hex=word,reader_exit_ok=ok,reader_native_status=native_status,
        transcript_file=path,transcript_bytes=#raw})
  assert(ok,"witness reader failed or timed out; transcript preserved")
  return word and tonumber(word,16) or nil
end
local function pool_config()
  local raw
  if os.getenv("G1_HOST_OFFLINE") == "1" then
    local f=assert(io.open(assert(os.getenv("G1_POOL_CONFIG_JSON")),"rb")); raw=f:read("*a"); f:close()
  else
    raw=output("/usr/bin/g1m-config pool-json 2>/dev/null")
  end
  local ok, cfg=pcall(json.decode,raw)
  assert(ok and cfg and cfg.url and cfg.user, "pool config unavailable")
  local host,port=tostring(cfg.url):match("^[%w%+%-]+://([^:/]+):?(%d*)")
  if not host then host,port=tostring(cfg.url):match("^([^:/]+):?(%d*)") end
  assert(host and host:match("^[%w%.%-]+$") and port:match("^%d*$"))
  return cfg,host,tonumber(port ~= "" and port or "3030")
end
local function connect_pool(cfg,host,port)
  local base="/tmp/g1-custom-host-" .. tostring(os.time()) .. "-" .. tostring(math.random(100000,999999))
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
  -- Recovered stock lane-two transformation, matching the verified Stage E lane.
  local b=s:byte(3)
  return s:sub(1,2) .. string.char(math.floor(b/64)*64 + (b%16) + 32,0) .. s:sub(5,8)
end
local function work_frame(job)
  local seed=random_seed(); local d=job.difficulty; local trailer={}
  for i=7,0,-1 do trailer[#trailer+1]=string.char(math.floor(d/256^i)%256) end
  local body=string.char(0,0)..job.prepow..seed..table.concat(trailer)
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
  if st then
    pcall(function() st.writer:close() end)
    os.execute("kill $(cat " .. q(st.pidf) .. " 2>/dev/null) >/dev/null 2>&1 || true")
    os.remove(st.inf); os.remove(st.outf); os.remove(st.pidf)
  end
end
if os.getenv("G1_HOST_SELFTEST") == "1" then
  local source=assert(io.open(assert(arg[8]),"rb")); local saved=assert(source:read(260)); source:close()
  source=assert(io.open(assert(arg[9]),"rb")); local proof=assert(source:read(186)); source:close()
  assert(frame_ok(saved,0,260) and frame_ok(proof,4,186))
  local j={prepow=saved:sub(5,242),difficulty=21,job_id=17,height=123}
  local generated=work_frame(j)
  assert(#generated==260 and frame_ok(generated,0,260))
  assert(generated:sub(251,258)==string.char(0,0,0,0,0,0,0,21))
  local submit=result_json("1000",j,proof)
  assert(submit:find('"job_id":17',1,true) and submit:find('"nonce":',1,true))
  assert(submit:find('"nonce":14676361472820231568',1,true))
  assert(assert(json.decode('{"method":"job","params":{"difficulty":21}}')).params.difficulty==21)
  io.stdout:write("custom_host_codec_selftest_ok\n")
  os.exit(0)
end
local function main()
  assert(bounded_reader,"bounded reader supervisor required")
  assert(tty=="/dev/ttyS1" or os.getenv("G1_HOST_OFFLINE")=="1", "only qualified UART supported")
  assert(health_ok(),"initial health gate failed")
  local boot=assert((output("cat /proc/sys/kernel/random/boot_id")):match("([0-9a-f%-]+)"))
  RUN_ID=boot .. "-" .. tostring(os.time())
  local run_dir=assert(os.getenv("G1_RUN_DIR"),"G1_RUN_DIR required for durable evidence")
  assert(run_dir:match("^/tmp/[A-Za-z0-9_/%.-]+$") and
         run_ok("test -d " .. q(run_dir) .. " && test ! -L " .. q(run_dir)),"invalid run directory")
  RUN_DIR=run_dir
  local start=mono(); emit({event="run_start",monotonic_ns=start})
  local last_health_ns=start
  local cfg,host,port=pool_config(); local st=connect_pool(cfg,host,port)
  ACTIVE_ST=st
  assert(run_ok("stty -F " .. q(tty) .. " 4000000 raw -echo -ixon -ixoff -crtscts min 0 time 1"))
  local serial=assert(io.open(tty,"r+b")); ACTIVE_SERIAL=serial
  local uart_raw=assert(io.open(run_dir.."/uart.rx.raw","wb")); ACTIVE_UART_RAW=uart_raw
  assert(serial:write(A4)); assert(serial:flush())
  file(run_dir.."/a4.enqueued.bin",A4)
  emit({event="a4_enqueued",monotonic_ns=mono(),raw_frame_hex=hex(A4)})
  local pending={}; local current=nil; local latest=nil; local generation=0; local epoch=1
  local require_distinct=os.getenv("G1_REQUIRE_DISTINCT_JOB")=="1"
  local expect_sensor=os.getenv("G1_EXPECT_SENSOR_STATUS")=="1"
  local last_prepow=nil
  local external_witness=os.getenv("G1_EXTERNAL_WITNESS")=="1"
  local arm=false; local replied=false; local rx=""; local next_id=1000
  local seen={}; local pool_generation=1
  local last_arm_read_ns=0
  local sample_offsets={1000000000,4000000000,8000000000}
  while mono()-start < max_seconds*1000000000 do
    if current then assert(mono()-current.sent_ns<=30000000000,"active work timeout") end
    for _,entry in pairs(pending) do
      assert(mono()-entry.submit_ns<=15000000000,"pool response timeout")
    end
    if mono()-last_health_ns>=2000000000 then
      assert(health_ok(),"health gate failed")
      last_health_ns=mono()
    end
    if expect_sensor and current then
      local age=mono()-current.sent_ns
      assert(current.sensor_at or age<=5000000000,"guarded CMD03 missing after work")
    end
    for _,line in ipairs(poll_pool(st)) do
      local ok,obj=pcall(json.decode,line)
      if ok and type(obj)=="table" then
        if tostring(obj.id or "")==st.login_id then
          assert(obj.result=="ok" and not obj.error,"pool login failed")
          st.logged_in=true
          emit({event="pool_login",monotonic_ns=mono(),accepted=true})
        end
        local j=pool_job(obj.method=="job" and obj.params or (tostring(obj.id or "")==st.template_id and obj.result or nil))
        if j then latest=j; emit({event="pool_job",monotonic_ns=mono(),pool_generation=pool_generation,
                                 pool_job_id=j.job_id,height=j.height,difficulty=j.difficulty_text}) end
        local id=tostring(obj.id or "")
        if pending[id] then
          local p=pending[id]; pending[id]=nil
          local accepted=obj.result=="ok"
          local rejection=obj.error and json.encode(obj.error) or (accepted and "" or tostring(obj.result or "unknown"))
          emit({event="pool_response",submit_id=id,pool_accepted=accepted,
                rejection_text=rejection,response_monotonic_ns=mono(),
                submit_monotonic_ns=p.submit_ns,generation_id=p.generation,pool_generation=p.pool_generation,
                pool_job_id=p.job_id,height=p.height,difficulty=p.difficulty,cmd00_sha256=p.work_hash,
                cmd04_sha256=p.result_hash,nonce_hex=p.nonce_hex,proof_sha256=p.proof_hash,
                proof_signature=p.signature})
        end
      end
    end
    local chunk=serial:read(256)
    if chunk and #chunk>0 then
      assert(uart_raw:write(chunk)); assert(uart_raw:flush())
      rx=rx..chunk
    end
    while #rx>=8 do
      if rx:sub(1,2)~=string.char(0xff,0x55) then rx=rx:sub(2)
      else
        local cmd=rx:byte(3); local need=cmd==4 and 186 or 8
        if #rx<need then break end
        local f=rx:sub(1,need); rx=rx:sub(need+1)
        if cmd==3 and f==A4_REPLY then
          replied=true
          file(run_dir.."/a4.reply.bin",f)
          emit({event="a4_reply",monotonic_ns=mono(),raw_frame_hex=hex(f)})
        elseif cmd==3 then
          assert(expect_sensor and current,"unexpected CMD03 status")
          assert(frame_ok(f,3,8) and f:byte(4)==0 and
                 bcd_word_ok(f:byte(5),f:byte(6)),"invalid guarded CMD03")
          if not current.sensor_at then
            current.sensor_at=mono(); current.sensor_raw=hex(f)
            current.sensor_bytes=f:sub(5,6)
            file(run_dir.."/cmd03-first-"..tostring(current.generation)..".bin",f)
            emit({event="sensor_status_raw",monotonic_ns=current.sensor_at,
                  generation_id=current.generation,raw_frame_hex=current.sensor_raw,
                  sensor0_bcd_hex=hex(current.sensor_bytes)})
          else
            emit({event="sensor_status_extra_raw",monotonic_ns=mono(),
                  generation_id=current.generation,raw_frame_hex=hex(f),
                  sensor0_bcd_hex=hex(f:sub(5,6))})
          end
        elseif cmd==4 then
          assert(frame_ok(f,4,186),"CMD04 transport CRC or framing error")
          assert(current,"CMD04 without active generation")
          assert(serial:write(ACK)); assert(serial:flush()) -- prompt ACK before proof check
          if expect_sensor then
            assert(current.sensor_at,"CMD04 without guarded CMD03")
            assert(f:sub(181,182)==current.sensor_bytes,
                   "CMD04 sensor0 does not match guarded CMD03")
          end
          local result_path=run_dir.."/cmd04-"..tostring(current.generation)..".bin"; file(result_path,f)
          local result_hash=sha(result_path)
          local status=run_ok(q(proof_gate).." "..q(current.path).." "..q(result_path).." >/dev/null 2>&1")
          local proof_path=run_dir.."/proof-"..tostring(current.generation)..".bin"; file(proof_path,f:sub(13,180))
          local proof_hash=sha(proof_path)
          local identity_path=run_dir.."/identity-"..tostring(current.generation)..".bin"; file(identity_path,f:sub(5,180))
          local signature=sha(identity_path)
          emit({event="proof_check",monotonic_ns=mono(),generation_id=current.generation,
                cmd00_sha256=current.work_hash,cmd04_sha256=result_hash,proof_sha256=proof_hash,valid=status})
          local changed=not same_job(current.job,latest)
          local same_height=latest and current.job.height==latest.height
          local obsolete=changed and not same_height
          if changed and same_height then
            emit({event="prior_same_height_candidate",monotonic_ns=mono(),
                  generation_id=current.generation,pool_job_id=current.job.job_id,
                  current_pool_job_id=latest.job_id,height=current.job.height,
                  cmd00_sha256=current.work_hash})
          end
          if obsolete then
            emit({event="result_rejected",monotonic_ns=mono(),reason="obsolete_pool_job",
                  generation_id=current.generation,cmd00_sha256=current.work_hash,
                  cmd04_sha256=result_hash})
          end
          if status and not seen[signature] and not obsolete then
            seen[signature]=true; local id=tostring(next_id); next_id=next_id+1
            local raw=result_json(id,current.job,f); local submit_ns=mono()
            assert(st.writer:write(raw,"\n")); assert(st.writer:flush())
            local p={submit_ns=submit_ns,generation=current.generation,pool_generation=pool_generation,
                     job_id=current.job.job_id,height=current.job.height,difficulty=current.job.difficulty_text,
                     work_hash=current.work_hash,result_hash=result_hash,nonce_hex=hex(f:sub(5,12)),
                     proof_hash=proof_hash,signature=signature}; pending[id]=p
            emit({event="pool_submit",monotonic_ns=submit_ns,submit_monotonic_ns=submit_ns,
                  submit_id=id,generation_id=p.generation,pool_generation=p.pool_generation,
                  pool_job_id=p.job_id,height=p.height,difficulty=p.difficulty,cmd00_sha256=p.work_hash,
                  cmd04_sha256=p.result_hash,nonce_hex=p.nonce_hex,proof_sha256=p.proof_hash,proof_signature=p.signature})
          end
          current=nil; arm=false; epoch=epoch+1
        end
      end
    end
    if not external_witness and current and current.witness_sample and current.witness_sample<=#sample_offsets and
       mono()-current.sent_ns>=sample_offsets[current.witness_sample] then
      witness(boot,"work+"..tostring(math.floor(sample_offsets[current.witness_sample]/1000000000)).."s")
      current.witness_sample=current.witness_sample+1
    end
    if replied and not arm and not current and generation<max_work and
       mono()-last_arm_read_ns>=200000000 then
      last_arm_read_ns=mono()
      local word=witness(boot,"arm")
      if word==0x4db60000+epoch then arm=true
      elseif word and not (epoch==1 and (word==0x5f3eb671 or word==0x4db5e101 or word==0x4db5e102)) and
             word~=0x4db70000+(epoch-1) and word~=0x4db60000+(epoch-1) then
        error(string.format("unexpected witness 0x%08x",word)) end
    end
    if arm and st.logged_in and latest and not current and generation<max_work and
       (not require_distinct or not last_prepow or latest.prepow ~= last_prepow) then
      generation=generation+1; local frame=work_frame(latest)
      local path=run_dir.."/cmd00-"..tostring(generation)..".bin"
      file(path,frame); local digest=sha(path); local t=mono()
      assert(serial:write(frame)); assert(serial:flush()); arm=false
      t=mono()
      current={job=latest,generation=generation,work_hash=digest,path=path,sent_ns=t,witness_sample=1}
      last_prepow=latest.prepow
      if external_witness then
        atomic_file(run_dir.."/cmd00.sent",string.format("G1_CMD00_SENT_V1 %s %d %.0f %s\n",
                    boot,generation,t,digest))
      end
      emit({event="work_dispatch",monotonic_ns=t,generation_id=generation,mcu_epoch=epoch,
            pool_generation=pool_generation,pool_job_id=latest.job_id,height=latest.height,
            difficulty=latest.difficulty_text,cmd00_sha256=digest})
    end
    if generation>=max_work and not current and next(pending)==nil then break end
  end
  assert(generation>=max_work and not current and next(pending)==nil,"bounded_window_expired")
  uart_raw:close(); ACTIVE_UART_RAW=nil
  serial:close(); ACTIVE_SERIAL=nil; cleanup(st); ACTIVE_ST=nil
  emit({event="run_end",monotonic_ns=mono(),wall_watts=json.null})
end
local ok,err=pcall(main)
if not ok then
  if ACTIVE_SERIAL then pcall(function() ACTIVE_SERIAL:close() end) end
  if ACTIVE_UART_RAW then pcall(function() ACTIVE_UART_RAW:close() end) end
  if ACTIVE_ST then cleanup(ACTIVE_ST) end
  if RUN_ID then emit({event="run_end",monotonic_ns=mono(),stop_reason=tostring(err)}) end
  io.stderr:write("custom_host_stop: ",tostring(err),"\n"); os.exit(1)
end
