"""Commissioning-only status surface. No launch, bus access or profile fallback."""
from tach_service import once
import subprocess as sp

STATUS = b"""#!/bin/sh
echo 'Content-Type: application/json'
echo 'Cache-Control: no-store'
echo
exec /usr/bin/g1-cooling --status
"""
DISABLED = b"""#!/bin/sh
echo 'Status: 503 Service Unavailable'
echo 'Content-Type: application/json'
echo 'Cache-Control: no-store'
echo
echo '{"ok":false,"error":"Unavailable during cooling commissioning"}'
"""
VIEW = """
function commissioningView(s){
  const c=s.cooling, now=s.status_uptime_s;
  const elapsed=t=>Number.isFinite(now)&&Number.isFinite(t)&&t>=0&&t<=now?now-t:Infinity;
  const current=c&&c.mining_allowed===false&&elapsed(c.uptime_s)<3;
  const valid=current&&c.tach_state===1&&c.floor_ms>0&&elapsed(c.floor_ms/1000)<12&&
    Array.isArray(c.display_rpm)&&c.display_rpm.length===4&&
    c.display_rpm.every(r=>Number.isInteger(r)&&r>=4025&&r<=12500);
  const complete=current&&Array.isArray(c.failure)&&c.failure.length===4&&c.failure.every(x=>x===0);
  const ordered=valid&&c.legacy_inhibited===true&&complete&&c.post_request===true&&c.begin_ms>0&&
    c.begin_ms<=c.end_ms&&c.end_ms<c.floor_ms;
  return {
    inhibited:current&&c.legacy_inhibited===true,
    fans:valid?c.display_rpm.join(" / ")+" indicated rpm":"--",
    request:current&&c.request_pct===100&&elapsed(c.attempt_s)<125?(complete?"100% requested":"PWM command failed"):"Unconfirmed",
    detail:current?(valid?(ordered?"Four tach signals after request":"Signals not linked to latest request"):c.tach_state===0?"Waiting for tach signals":"Tach feedback unavailable"):"Cooling status unavailable",
    fault:current&&Number.isInteger(c.latched_mask)&&c.latched_mask!==0?
      "Recorded fault mask 0x"+c.latched_mask.toString(16):"Temperature unverified"
  };
}
function showCommissioning(s){
  const v=commissioningView(s);
  for(const id of ["temp","powerCard","vddr","vcore","ddr","coreResets"])$(id).textContent="--";
  $("subtitle").textContent="Cooling commissioning - Mining inhibited";
  $("fanavg").textContent=v.fans;
  $("coolingTarget").textContent=v.request;
  $("coolingAge").textContent=v.detail;
  $("railStatus").textContent=v.inhibited?"Legacy helpers disabled":"Bridge status unverified";
  $("fault").textContent=v.fault;
  if(!v.inhibited){
    $("subtitle").textContent="Cooling commissioning - Check miner startup paths";
    $("runstatus").textContent="Startup inhibition unverified";
    setState("check startup","bad");
  }else setState("mining inhibited","warn");
}
"""


def stage(changes):
    for body in (STATUS, DISABLED):
        sp.run(["sh","-n"],input=body,check=True)
    changes["www/cgi-bin/custom-miner-status"]=STATUS
    for path in ("g1-debug","g1-admin","g1-rail-telemetry"):
        changes["www/cgi-bin/"+path]=DISABLED
    html=changes["www/index.html"].decode()
    html=once(html,"function statusUnavailable(){",VIEW+"function statusUnavailable(){\n  showCommissioning({});")
    html=once(html,"    render(status);","    render(status);\n    showCommissioning(status);")
    html=once(html,"  const sideLoads=Promise.allSettled([loadProfileSafe(),loadRailsSafe(),loadHistorySafe()]);",
              "  const seq=++tick.sequence;")
    html=once(html,"    status=await fetchJson(\"/cgi-bin/custom-miner-status\",4000);",
              "    status=await fetchJson(\"/cgi-bin/custom-miner-status\",1500); if(seq!==tick.sequence)return;")
    html=once(html,'    console.warn("status fetch failed",e);','    if(seq!==tick.sequence)return;')
    html=once(html,"  await sideLoads;","")
    html=once(html,"setInterval(tick,10000);","setInterval(tick,2000);")
    html=once(html,"loadTheme();\nloadHistoryCache();","tick.sequence=0;\nloadTheme();")
    changes["www/index.html"]=html.encode()
