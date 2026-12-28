-- Run from the repository root with Lua 5.1. Compile the whole reader, then
-- execute only its sensor/control functions and decoded status branch.
local file = assert(io.open("src/miner/custom-grin-miner.lua", "rb"))
local source = file:read("*a")
file:close()
assert(loadfile("src/miner/custom-grin-miner.lua"))
local function section(first, after)
  local a = assert(source:find(first, 1, true))
  local b = assert(source:find(after, a, true))
  return source:sub(a, b - 1)
end
local factory = section("local function record_fan_error(", "local function start_fan_tach_monitor(")
  .. section("local function update_fault_state(", "local function write_stats(")
  .. "\nreturn maybe_update_fan_control, update_fault_state, record_chunk, function(frame, buf)\n"
  .. "if false then "
  .. section("elseif frame[3] == 0x03 and frame[4] == 0", "push_bounded(stats.status_frame_samples,")
  .. "\nend end"

local function setup()
  local stats = {board_temps_c={}, chip_temps_c={}, chip_status={}, fan_control_errors={}, stratum_connected=true,
                 fan_control_temp_c=0, seconds_since_valid_job=0, seconds_since_last_result=0,
                 uart_frame_type_counts={}, uart_status_frames=0}
  local t = {now=1000, uptime=0, wall_offset=0, sysfs="", writes={}, stats=stats}
  local env = {
    stats=stats, start_time=t.now, fan_auto_enabled=true, pwm_helper="fake",
    fan_min_percent=50, fan_max_percent=100, fan_target_c=55, fan_hard_c=70,
    FAN_CONTROL_INTERVAL_SECONDS=20, FAN_TEMP_FAILSAFE_SECONDS=30,
    SENSOR_POLL_INTERVAL_SECONDS=10, FAN_PWM_REAPPLY_SECONDS=120,
    string=string, math=math, ipairs=ipairs, pairs=pairs, tonumber=tonumber, tostring=tostring,
    io={open=function(path, mode)
      assert(path=="/proc/uptime" and mode=="r")
      if t.unavailable then return nil end
      return {read=function() return t.bad_line or string.format("%.2f 0.00",t.uptime) end,
              close=function() return true end}
    end},
    trim=function(v) return v end, shell_quote=function(v) return v end,
    cmd_output=function()
      if t.before_poll then t.before_poll() end
      return t.sysfs
    end,
    set_fault_led=function(value) t.led=value end,
    push_bounded=function(list,item) table.insert(list,item) end,
    os={time=function() return t.now end, date=function(_, at) return tostring(at or t.now) end,
        execute=function(cmd)
          if cmd:match("^%[ %-x fake %]") then return 0 end
          local percent = assert(tonumber(cmd:match("^fake (%d+) ")))
          table.insert(t.writes, percent)
          return t.fail and 1 or 0
        end}
  }
  local update, faults, receive, status = setfenv(assert(loadstring(factory, "@fan-control")),env)()
  stats.uart_runtime_rx_bytes=0
  function t.read(seconds, bytes)
    t.now=1000+seconds+t.wall_offset
    t.uptime=seconds
    receive(bytes)
  end
  function t.status_only(seconds, raw)
    t.uptime=seconds
    t.now=1000+seconds
    receive(8)
    status({255,85,3,0,math.floor(raw/256),raw%256},{})
  end
  function t.step(seconds, raw, chip, remaining)
    t.now=1000+seconds+t.wall_offset
    t.uptime=seconds
    if raw then
      if not remaining then receive(8) end
      status({255,85,3,chip or 0,math.floor(raw/256),raw%256},remaining or {})
    end
    update()
    faults("running", t.now)
    assert(t.led==stats.fault)
  end
  return t
end

-- A stalled loop cannot command cooling while stalled. Observe just the
-- decode before control resumes. Fresh telemetry cannot renew a decision.
local t=setup()
t.step(0,550)
t.status_only(70,576)
assert(t.stats.fan_control_temp_c==57.6 and t.stats.fan_decision_temp_c==55)
assert(t.stats.fan_decision_uptime_s==0 and t.stats.fan_decision_percent==50)
assert(t.stats.fan_decisions==1 and t.stats.fan_apply_successes==1)
-- M33 snapshot ages: UART 71 s old, fan decision 47 s old. Model a
-- returning control loop. The optional sensor process may fail to return.
t=setup()
t.step(0,550)
t.step(24)
local polled=false
t.before_poll=function()
  polled=true
  assert(t.writes[2]==100, "expired temperature must select maximum before sensor polling")
end
t.step(71)
assert(polled and t.led and t.stats.fan_decision_reason=="sensor_timeout")
assert(t.stats.fan_decisions==3)
assert(t.stats.fan_peak_gap_s==47 and t.stats.fan_peak_gap_end_decision==3)
t.before_poll=nil
t.step(72,550)
assert(#t.writes==2 and t.stats.fan_decision_percent==100)
t.step(91,550)
assert(t.stats.fan_peak_gap_s==47 and t.stats.fan_peak_gap_end_decision==3)
assert(t.writes[3]==50 and not t.led)

-- Failed maximum request followed by a new sysfs sample. Keep failure
-- visible and retry on the next scheduled turn using the fresh input.
for _,raw in ipairs({55000,71000}) do
  t=setup()
  t.step(0,550)
  t.fail=true
  t.sysfs="test="..raw.."\n"
  t.step(31)
  assert(t.stats.fan_pwm_source=="pwm_apply_failed" and t.led)
  assert(t.stats.fan_pwm_percent==50 and t.stats.fan_decision_temp_c==-999)
  assert(t.stats.fan_control_temp_c==raw/1000 and #t.writes==2)
  t.fail=false
  t.step(32)
  assert(#t.writes==2)
  t.step(51)
  assert(t.writes[3]==(raw==71000 and 100 or 50))
  assert(t.stats.fan_pwm_source=="pwm_control")
end

-- A cached maximum is a decision, not another physical write.
t=setup()
t.step(0,710)
t.step(31)
t.step(32)
assert(t.stats.fan_control_temp_c==0 and t.stats.fan_decisions==2)
assert(t.stats.fan_decision_reason=="sensor_timeout" and #t.writes==1)

-- Synthetic delayed status. With continuing control turns the corrected
-- reader requests maximum cooling during the gap. A later status must
-- not rewrite the recorded input for that request.
t=setup()
t.step(0,550)
t.step(20)
t.step(40)
t.step(60)
t.step(70,576)
t.step(75)
assert(t.stats.fan_control_temp_c==57.6 and t.stats.fan_decision_uptime_s==60)
assert(t.stats.fan_decision_reason=="sensor_timeout" and t.stats.fan_decision_temp_c==-999)
assert(t.stats.fan_decision_percent==100 and t.writes[#t.writes]==100)
t.step(80)
assert(t.stats.fan_decision_temp_c==57.6 and t.stats.fan_decision_reason=="curve")
t=setup()
t.step(0,550)
t.step(5,576)
assert(t.stats.fan_control_temp_c==57.6 and t.stats.fan_decision_temp_c==55)
assert(t.stats.fan_decision_reason=="curve" and t.stats.fan_decisions==1)
t.fail=true
t.step(6,710)
assert(t.stats.fan_decision_reason=="hot_status" and t.stats.fan_decision_temp_c==71)
assert(t.stats.fan_decision_percent==100 and t.stats.fan_apply_successes==1)
assert(t.stats.fan_apply_attempt_decision==2 and t.stats.fan_apply_success_decision==1)
assert(t.stats.fan_pwm_source=="pwm_apply_failed")
t=setup()
t.step(0,550)
t.step(20)
t.step(30)
assert(t.stats.fan_decisions==2 and t.stats.fan_decision_uptime_s==20)
assert(t.stats.fan_apply_attempt_decision==1 and t.stats.fan_apply_success_decision==1)
assert(t.stats.fan_apply_attempts==1 and t.stats.fan_apply_successes==1)
assert(t.stats.fan_apply_success_uptime_s==0 and t.stats.fan_decision_percent==50)
assert(#t.writes==1 and t.writes[1]==50 and not t.led)
t.step(31)
assert(t.writes[2]==100 and t.stats.sensor_source=="missing", "UART loss must request maximum")
assert(t.stats.fan_decision_temp_c==-999 and t.stats.fan_decision_reason=="sensor_timeout")
assert(t.led and t.stats.fault_reasons[1]=="fan_temp_stale")
t.step(63)
assert(t.stats.fan_pwm_percent==100 and t.stats.fan_control_temp_c==0)
t.step(83,550)
assert(t.writes[3]==50 and t.stats.sensor_source=="uart_status" and not t.led)

t=setup()
t.step(0,550)
t.step(20,0)
t.step(31)
assert(t.writes[2]==100, "a zero status must not renew freshness")

t=setup()
t.step(0,550)
t.sysfs="test=56000\n"
t.step(31)
assert(t.writes[2]==100 and t.stats.sensor_source=="live_sysfs")
assert(t.stats.fan_decision_reason=="sensor_timeout" and #t.writes==2)
t.step(51)
assert(t.writes[3]==58 and t.stats.fan_decision_reason=="curve")
t.sysfs=""
t.step(71)
t.step(82)
assert(t.writes[4]==100, "sysfs loss")

t=setup()
t.step(0)
assert(not t.led)
t.step(31)
assert(t.writes[1]==100 and t.led, "startup without temperature")

t=setup()
t.step(0,550)
t.fail=true
t.step(31)
assert(t.stats.fan_decision_percent==100 and t.stats.fan_apply_attempts==2)
assert(t.stats.fan_apply_successes==1 and t.stats.fan_apply_success_uptime_s==0)
assert(t.writes[2]==100 and t.stats.fan_pwm_source=="pwm_apply_failed")
assert(table.concat(t.stats.fault_reasons,",")=="fan_temp_stale,fan_pwm_apply_failed")
assert(t.stats.fan_pwm_percent==50, "failed write must not claim success")
t.fail=false
t.step(51)
assert(t.writes[3]==100 and t.stats.fan_pwm_source=="pwm_control")
assert(table.concat(t.stats.fault_reasons,",")=="fan_temp_stale")
t.step(71,710)
assert(table.concat(t.stats.fault_reasons,",")=="high_temp")
t.step(102)
assert(t.led and t.stats.fault_reasons[1]=="fan_temp_stale")
t.step(122,550)
assert(not t.led)

t=setup()
t.step(0,550)
t.wall_offset=3600
t.step(20)
assert(not t.led and #t.writes==1)
t.wall_offset=-60
t.step(30)
assert(not t.led and #t.writes==1)
t.step(30.01)
assert(t.led and t.writes[2]==100, "wall-clock rollback hid expiry")

t=setup()
t.sysfs="test=55000\n"
t.step(0,550)
t.step(1,710)
assert(t.writes[2]==100 and t.led, "hot UART must bypass rate limit")
for i=2,21 do t.step(i,550,1) end
assert(t.stats.fan_control_temp_c==71 and t.led and #t.writes==2)
t.step(41,550,1)
assert(t.writes[3]==50 and not t.led, "old chip reading must expire independently")

t=setup()
t.sysfs="test=71000\n"
t.step(0,550)
t.step(1,550)
assert(t.stats.fan_control_temp_c==71 and t.writes[1]==100 and t.led)

t=setup()
t.step(0,550)
t.fail=true
t.step(1,710)
for i=2,20 do t.step(i,710) end
assert(#t.writes==2 and t.stats.fan_pwm_source=="pwm_apply_failed")
t.fail=false
t.step(21,710)
assert(t.writes[3]==100 and t.stats.fan_pwm_source=="pwm_control")

t=setup()
t.step(0,550)
t.unavailable=true
for i=1,8 do t.step(i) end
assert(#t.writes==2 and t.writes[2]==100 and t.stats.fault_reasons[1]=="fan_clock_unavailable")
assert(t.stats.fan_unclocked_decisions==1 and t.stats.fan_decision_uptime_s==-1)
t.unavailable=false
t.bad_line="unparseable"
t.step(9)
assert(#t.writes==2 and t.led)
t.bad_line=nil
for i=10,19 do
  t.unavailable=i%2==0
  t.step(i,550)
end
assert(#t.writes==2 and t.led, "intermittent time must not toggle PWM")
t.step(20,550)
t.step(40,550)
assert(t.writes[3]==50 and not t.led)
assert(t.stats.fan_peak_gap_s==nil or t.stats.fan_peak_gap_s==-1)
t.step(39)
assert(t.writes[4]==100 and t.led, "regressing uptime")

t=setup()
t.step(0,550)
t.unavailable=true
t.fail=true
t.step(1)
assert(t.stats.fan_pwm_source=="pwm_apply_failed" and #t.writes==2)
t.fail=false
for i=2,65 do t.step(i) end
assert(#t.writes==3 and t.writes[3]==100 and t.stats.fan_pwm_percent==100)
assert(table.concat(t.stats.fault_reasons,",")=="fan_clock_unavailable")

t=setup()
t.step(0,550)
t.step(31)
t.unavailable=true
t.fail=true
for i=32,80 do t.step(i) end
assert(#t.writes==4, "persistent double fault must not cause a write loop")
assert(table.concat(t.stats.fault_reasons,",")=="fan_clock_unavailable,fan_temp_stale,fan_pwm_apply_failed")
t=setup()
t.read(0,4)
t.read(3,12)
t.step(20,550,0,{1,2,3,4,5,6,7,8})
assert(t.stats.uart_status_first_read_s==0 and t.stats.uart_status_last_read_s==3)
assert(t.stats.uart_status_decode_s==20 and t.stats.uart_status_end_byte==8)
assert(t.stats.sensor_updated_at=="1000" and t.stats.last_status_frame_epoch==1020)
t.step(21,550,0,{})
assert(t.stats.uart_status_first_read_s==3 and t.stats.sensor_updated_at=="1003")
t.step(34)
assert(t.writes[#t.writes]==100 and t.led, "decode must not extend freshness")
t=setup()
t.read(0,8)
t.step(31,550,0,{})
assert(t.stats.uart_status_expired==1 and t.writes[1]==100 and t.led)
t=setup()
for i=1,65 do t.read(0,8) end
local tail={}
for i=1,512 do tail[i]=0 end
t.step(1,550,0,tail)
assert(t.stats.uart_status_untracked==1 and t.writes[1]==100)
t=setup()
t.read(0,16)
t.fail=true
t.step(31,550,0,{1,2,3,4,5,6,7,8})
assert(t.stats.fault_reasons[1]=="fan_status_age_unknown_or_expired")
t.step(40,550,0,{})
assert(#t.writes==1)
t.fail=false
t.step(51)
assert(#t.writes==2 and t.writes[2]==100)
t.step(71,550)
assert(t.writes[3]==50 and not t.led)
-- A poll entered at age 29 can return after the input has expired.
t=setup()
t.step(0,550)
t.before_poll=function() t.uptime=31 end
t.step(29)
assert(t.writes[2]==100 and t.stats.fan_decision_reason=="poll_timeout")
assert(t.stats.fan_decision_uptime_s==31 and t.led)
t=setup()
t.step(0,550)
t.sysfs="test=55000\n"
t.before_poll=function() t.uptime=31 end
t.fail=true
t.step(29)
assert(t.writes[2]==100 and t.stats.fan_pwm_source=="pwm_apply_failed" and t.led)
t.fail=false
t.before_poll=nil
t.step(32)
assert(#t.writes==2 and t.led)
t.step(51)
assert(t.writes[3]==50 and not t.led)
t=setup()
t.step(0,550)
t.before_poll=function() t.unavailable=true end
t.step(29)
assert(t.writes[2]==100 and t.stats.fan_decision_reason=="clock_unavailable")
for _,failure in ipairs({false,true}) do
  for _,loss in ipairs({false,true}) do
    t=setup()
    t.step(0,550)
    t.sysfs="test=71000\n"
    t.before_poll=function() t.uptime=31; t.unavailable=loss end
    t.fail=failure
    t.step(29)
    assert(t.writes[2]==100 and t.stats.fan_decision_temp_c==-999)
    assert(t.stats.fan_control_temp_c==71 and t.led)
    assert(table.concat(t.stats.fault_reasons,","):find("high_temp",1,true))
    assert((t.stats.fan_pwm_source=="pwm_apply_failed")==failure)
  end
end
-- Recorded A4 control reply. Its payload would otherwise decode as 42.148 C.
t=setup()
t.step(0,550)
local sensor_time=t.stats.sensor_updated_at
t.step(29,0xa4a4)
assert(t.stats.uart_status_frames==1 and t.stats.uart_a4_replies==1)
assert(t.stats.sensor_updated_at==sensor_time and t.stats.last_status_frame_epoch==1000)
t.step(31)
assert(t.writes[2]==100 and t.led)
print("Fan control checks passed with simulated clock, sensor input and PWM helper")
