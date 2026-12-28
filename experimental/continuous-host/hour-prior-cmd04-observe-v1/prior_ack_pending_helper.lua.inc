-- The prior-result ACK gate accepts all encoded progress classes. Phase and
-- full generation identify ACK_PENDING; a rescue is not a prerequisite.
local function prior_ack_pending_marker(word, generation)
  if not word or generation<1 or generation>240 then return nil end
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
