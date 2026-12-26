// Run with node scripts/test-cooling-status.cjs. No browser or network needed.
const assert = require('node:assert/strict');
const html = require('node:fs').readFileSync(__dirname+'/../src/web/index.html','utf8');
const begin = html.indexOf('function coolingSnapshot(');
const end = html.indexOf('function statusUnavailable()',begin);
assert(begin >= 0 && end > begin);
const snapshot = require('node:vm').runInNewContext('('+html.slice(begin,end)+')');
const base = {
  controller_running:true, fan_auto_enabled:true, sensor_source:'uart_status',
  fan_pwm_source:'pwm_control', fan_control_temp_c:56, temp:58,
  status_uptime_s:200, fan_input_uptime_s:195, fan_decision_uptime_s:194,
  fan_input_limit_s:30
};
assert.equal(snapshot(base).value,56);
const stale = snapshot({...base,fan_input_uptime_s:39,fan_decision_uptime_s:67,fan_control_temp_c:0});
assert.equal(stale.detail,'Input 161s · Decision 133s');
assert.equal(stale.issue,'Cooling data stale');
for (const change of [
  {status_uptime_s:null}, {fan_input_uptime_s:201}, {fan_input_uptime_s:169},
  {fan_decision_uptime_s:169}, {fan_input_limit_s:4}, {sensor_source:'missing'},
  {fan_control_temp_c:0}, {controller_running:false}, {fan_pwm_source:'pwm_apply_failed'}
]) {
  const state = snapshot({...base,...change});
  assert(state.issue);
  assert.equal(state.value,null);
}
