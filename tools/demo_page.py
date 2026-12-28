#!/usr/bin/env python3
"""Write one self-contained copy of the shipped dashboard with made-up values.

Usage: tools/demo_page.py OUTPUT.html [light|dark]
The page contacts nothing. It exists for screenshots and for reviewing the layout.
"""
import pathlib
import sys

DEMO = r"""
<script>
(function(){
  const now=Math.floor(Date.now()/1000),wave=(i,p,a)=>Math.sin(i/p)*a+Math.sin(i/(p*2.7))*a*.6;
  const history=Array.from({length:90},(_,i)=>({t:now-(89-i)*10,h:1.42+wave(i,7,.004),s:2.02+wave(i,9,.06),s1:2,s5:2,
    a:400+Math.floor(i/3),r:1,d:3,temp:56+wave(i,13,.7),la:now-20,sla:20}));
  const answers={
    "custom-miner-status":{status:"running",controller_running:true,pool_connected:true,status_epoch:now,updated_epoch:now,uptime_s:12600,
      uptime_seconds:12600,hashrate:1.42,hashrate_unit:"G/s",ddr_readback_mhz:1872,shares_per_min:2.02,accepted_per_min_5m:2.0,accepted_per_min_1m:2,fan_rpm:[3650,3600,3625,3600],accepted:430,rejected:1,duplicates:3,
      seconds_since_valid_job:4,seconds_since_last_result:21,last_accept_epoch:now-21,fan_control_temp_c:56.4,fan_percent:62,
      fan_control_target_c:65,fan_min_percent:50,vddr_mv:1300,vcore_mv:1080,ddr_mhz:1872,configured_pool_url:"stratum+tcp://pool.example:3030"},
    "custom-miner-profile":{profile:"safe",label:"Safe 1872 MHz",ddr_mhz:1872,vddr_mv:1300,vcore_mv:1080},
    "custom-miner-history":history,
    "g1-rail-telemetry":{ok:false,error:"no_pmbus_values"}};
  window.fetch=async url=>{const key=Object.keys(answers).find(k=>String(url).includes(k));
    return new Response(JSON.stringify(key?answers[key]:{}),{status:key?200:404})};
  try{localStorage.clear();localStorage.setItem("g1m-theme","THEME")}catch(e){}
  addEventListener("DOMContentLoaded",()=>{const b=document.createElement("div");b.textContent="DEMO DATA. NOT A MEASUREMENT";
    b.style.cssText="position:fixed;right:12px;bottom:12px;z-index:99;padding:8px 12px;background:#b45309;color:#fff;font:600 13px sans-serif;border-radius:6px";
    document.body.append(b)});
})();
</script>
"""

root = pathlib.Path(__file__).resolve().parents[1]
page = (root / "src/web/index.html").read_text(encoding="utf-8")
theme = sys.argv[2] if len(sys.argv) > 2 else "dark"
assert "<head>" in page and theme in ("light", "dark")
pathlib.Path(sys.argv[1]).write_text(page.replace("<head>", "<head>" + DEMO.replace("THEME", theme), 1), encoding="utf-8")
