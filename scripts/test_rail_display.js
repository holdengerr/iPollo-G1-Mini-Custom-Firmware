// Run with node scripts/test_rail_display.js. No device or browser required.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
for (const page of ["index", "admin"]) {
  const html = fs.readFileSync(__dirname + "/../src/web/" + page + ".html", "utf8");
  for (const match of html.matchAll(/<script>([\s\S]*?)<\/script>/g)) new vm.Script(match[1]);
  const source = html.split(/\r?\n/);
  const context = {railStatusEpoch:1000,profileInfo:{}};
  for (const name of ["hasPin","shownRailVoltage","profileVoltageText",...(page==="admin"?
         ["stockProfileFallback","recentRail"]:
         ["num","rail","updateRailCache","mergeRailInfo","stockFallbackMv","expectedVoltageText","hasNum","saneRailMv","railFresh","railAgeOk","railEpoch"])]) {
    const start = source.findIndex(line=>line.startsWith("function "+name+"("));
    assert(start>=0,name);
    let end=start;
    if (!source[start].endsWith("}")) {
      end=source.indexOf("}",start+1);
      assert(end>start,name);
    }
    vm.runInNewContext(source.slice(start,end+1).join("\n"),context);
  }
  if(page==="index"){
    const cache={ok:true,rails:{core:{pin_w:70}},updated_epoch:982};
    context.inputPowerEpoch=1100;
    context.inputPowerEma=130;
    context.updateRailCache({rail_status_epoch:1000,rail_telemetry:cache});
    assert.equal(context.railFresh(),true);
    assert.equal(context.inputPowerEma,null);
    context.updateRailCache({rail_status_epoch:1102,rail_telemetry:cache});
    assert.equal(context.railFresh(),false);
    context.updateRailCache({rail_status_epoch:1000});
    assert.equal(context.railFresh(),false);
  }
  for(const pin_w of [undefined,null,0,-1,1000,"",false])assert.equal(context.hasPin({pin_w}),false);
  assert.equal(context.hasPin({pin_w:74,pin_source:"missing"}),false);
  assert.equal(context.hasPin({pin_w:74}),true);
  assert.equal(context.hasPin({pin_w:74,pin_source:"0xc0-global/0x97"}),true);
  const show = context.shownRailVoltage;
  const sample = {dev:"0xc0-active-page",vout_mv:1060};
  assert.equal(show(sample,"--"),"1060 mV (bridge)");
  assert.equal(show({...sample,vout_source:"read_vout"},"--"),"1060 mV (bridge)");
  for (const dev of ["0x60-active-mini","0x62-active-mini"]) {
    for (const vout_source of [undefined,"vout_command_x2"])
      assert.equal(show({dev,vout_mv:1480,vout_source},"--"),"1480 mV (command)");
  }
  assert.equal(show({...sample,vout_source:"missing"},"--"),"--");
  assert.equal(show({...sample,vout_mv:-1},"--"),"--");
  assert.equal(show({vout_mv:1060},"--"),"--");
  assert(!context.profileVoltageText("vcore",{},{}).includes("0 mV"));
  for (const age of [-1,0,119,120,121]) {
    context.railInfo={ok:true,rails:{},updated_epoch:1000-age};
    const fresh=page==="index"?context.railFresh():
      context.recentRail(context.railInfo,{health:"fresh",age_seconds:age});
    assert.equal(fresh,age>=0&&age<120);
  }
}
console.log("Both pages passed voltage source and cache boundary checks");
