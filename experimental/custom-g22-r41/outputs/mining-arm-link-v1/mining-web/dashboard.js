'use strict';
const byId = id => document.getElementById(id);
const missing = 'Unavailable';
const format = new Intl.NumberFormat(undefined,{maximumFractionDigits:3});
const num = (n,unit='') => Number.isFinite(n) && n>=0 ? format.format(n)+unit : '—';
const yes = (b,on='Yes',off='No') => b===true ? on : b===false ? off : missing;
const label = value => typeof value==='string' && value.length ? value : missing;
const node = (tag,text) => Object.assign(document.createElement(tag),{textContent:text});
function table(id,rows) {
    byId(id).replaceChildren(...rows.flatMap(([k,v])=>[node('dt',k),node('dd',v)]));
}
const buttons = [...document.querySelectorAll('[data-op]')];
const boot=byId('boot'), pool=byId('pool');
const demo=document.body.dataset.preview==='true';
const svgNS='http://www.w3.org/2000/svg';
function shape(tag,attrs,parent){
    const el=document.createElementNS(svgNS,tag);
    for(const [k,v] of Object.entries(attrs))el.setAttribute(k,v);
    parent.append(el);return el;
}
const paths=['M3 3h7v7H3zM14 3h7v7h-7zM3 14h7v7H3zM14 14h7v7h-7z','M5 5h14v14H5zM9 9h6v6H9zM9 2v3m6-3v3M9 19v3m6-3v3M2 9h3m-3 6h3m14-6h3m-3 6h3','M12 10C3 1 4 12 10 12C1 21 12 20 12 14C21 23 20 12 14 12C23 3 12 4 12 10Z','M12 3l10 5-10 5L2 8zM2 12l10 5 10-5M2 16l10 5 10-5','M3 5h18v16H3zM7 3v4m10-4v4M3 10h18M7 15h3','M4 6h16M4 12h16M4 18h11','M3 4h18v16H3zM7 9l3 3-3 3m6 0h4'];
document.querySelectorAll('nav a').forEach((a,i)=>{
    const icon=shape('svg',{viewBox:'0 0 24 24','aria-hidden':'true',fill:'none',stroke:'currentColor','stroke-width':1.8,'stroke-linejoin':'round','stroke-linecap':'round'},a);
    shape('path',{d:paths[i]},icon);a.prepend(icon);
});
const plot=byId('chart'),scrub=byId('scrub'),period=byId('period');
let view=0,historyData=[],focusLine;
function point(){
    const i=Number(scrub.value),p=historyData[i];
    if(!p||!focusLine)return;
    const x=i*800/Math.max(1,historyData.length-1);
    focusLine.setAttribute('x1',x);focusLine.setAttribute('x2',x);
    byId('point').textContent=num(p[view+1])+' · '+num(Math.round(historyData.at(-1)[0]-p[0]))+' s before end';
}
function chart(d){
    const s=d.native?.sample,t=d.native?.uptime;
    let series=chart.data||[];
    if(d.demo) series=d.demo.series;
    else if(Number.isFinite(t)){
        if(series.length&&t<series.at(-1)[0])series=[];
        if(!series.length||t-series.at(-1)[0]>=15)series.push([t,s?.accepted_difficulty_per_min,s?.accepted_difficulty_per_kwh]);
        chart.data=series.filter(p=>p[0]>=t-3600);
    }
    historyData=series.filter(p=>p[0]>t-60*Number(period.value));
    const vals=historyData.map(p=>p[view+1]).filter(Number.isFinite);
    const unit=view?'Difficulty / kWh':'Accepted difficulty / min';
    plot.replaceChildren();byId('tickline').replaceChildren();
    const enough=vals.length>=2;
    scrub.hidden=!enough;
    byId('series').textContent=enough?unit+(demo?' · Example history':' · This page session'):view?'Energy history unavailable':'Waiting for rate history';
    byId('point').textContent='';
    const hi=Math.max(1,Math.ceil(Math.max(...vals)*1.12));
    ['high','middle','low'].forEach((key,i)=>byId(key).textContent=enough?num((2-i)*hi/2):'');
    plot.setAttribute('aria-label',byId('series').textContent);
    for(let i=0;i<5;i++)shape('path',{d:'M0 '+40*i+'h800',stroke:'#2a3946','stroke-dasharray':i===4?'0':'4 5'},plot);
    if(!enough)return;
    const color=view?'#74e1b9':'#79d7f6';
    const g=shape('linearGradient',{id:'shade',x1:0,y1:0,x2:0,y2:1},shape('defs',{},plot));
    shape('stop',{offset:0,'stop-color':color,'stop-opacity':.29},g);
    shape('stop',{offset:1,'stop-color':color,'stop-opacity':.015},g);
    const n=historyData.length-1;
    let line='';
    for(let i=0;i<=n;i++){
        const value=historyData[i][view+1];
        if(!Number.isFinite(value))continue;
        const gap=i===0||!Number.isFinite(historyData[i-1][view+1])||historyData[i][0]-historyData[i-1][0]>90;
        line+=(gap?'M':'L')+i*800/n+' '+(160-160*value/hi);
    }
    if(line.split('M').length===2&&vals.length===n+1)shape('path',{d:line+'L800 160H0Z',fill:'url(#shade)'},plot);
    shape('path',{d:line,stroke:color,'stroke-width':2.5,fill:'none','vector-effect':'non-scaling-stroke','stroke-linejoin':'round'},plot);
    focusLine=shape('line',{y1:0,y2:160,stroke:color,'stroke-dasharray':'4 4'},plot);
    for(let i=0;i<=4;i++)byId('tickline').append(node('span',i===4?'End':'−'+Math.round((4-i)*(historyData.at(-1)[0]-historyData[0][0])/240)+'m'));
    const follow=scrub.value===scrub.max;scrub.max=n;if(follow)scrub.value=n;point();
}
scrub.oninput=point;
plot.onpointermove=e=>{if(!scrub.hidden&&e.pointerType==='mouse'){scrub.value=Math.round(e.offsetX*Number(scrub.max)/plot.clientWidth);point()}};
period.onchange=()=>chart(last||{});
document.querySelectorAll('.mode').forEach(b=>b.onclick=()=>{
    view=Number(b.dataset.view);
    document.querySelectorAll('.mode').forEach(x=>x.setAttribute('aria-pressed',String(b===x)));
    chart(last||{});
});
function more(d,active,s,n){
    byId('state').classList.toggle('ok',active&&s.verified_per_min>0);
    const watts=d.demo?.watts;
    byId('watts').textContent=num(watts);
    byId('eff').textContent=num(active&&watts?Math.round(s.accepted_difficulty_per_min*60000/watts):s.accepted_difficulty_per_kwh);
    byId('version').textContent='Current firmware · '+label(d.demo?.version||s.version);
    chart(d);
}
const cool=byId('cool');
for(let i=0;i<4;i++){
    const l=node('label','Fan '+(i+1)),range=document.createElement('input'),value=node('output','50%');
    Object.assign(range,{type:'range',name:'fan'+i,min:25,max:100,value:50});
    range.oninput=()=>value.textContent=range.value+'%';
    l.append(range,value);byId('channels').append(l);
}
function manual(){cool.querySelectorAll('input[type=range]').forEach(i=>i.disabled=!demo||cool.elements.auto.checked)}
cool.elements.auto.onchange=manual;manual();
for(const form of document.querySelectorAll('form[data-demo]')){
    for(const input of form.querySelectorAll('button,select,input:not([type=range])'))input.disabled=!demo;
    if(!demo)form.querySelector('output').textContent='Unavailable in this build.';
    form.onsubmit=async e=>{
        e.preventDefault();
        if(!demo)return;
        const params=new URLSearchParams(new FormData(form));params.set('action',form.id);
        const out=form.querySelector('output');
        try{await request('command',params.toString());out.textContent='Applied to this demo.';refresh()}catch(err){out.textContent=err.message}
    };
}
if(demo){
    byId('preview').hidden=false;
    byId('pool-note').textContent='Use example values only. Changes stay in this page until reload.';
    pool.elements.password.closest('label').remove();
    pool.elements.url.value='stratum+tcp://192.0.2.8:3416';
    pool.elements.user.value='demo';
    pool.querySelector('button').textContent='Use Demo Pool';
    byId('backup').elements.backup.value='192.0.2.9:3416';
    byId('next').textContent='Runs on browser time while the preview stays open.';
    for(const id of ['api','metrics'])byId(id).onclick=e=>{
        e.preventDefault();
        const s=last?.native?.sample||{};
        byId('response').hidden=false;
        byId('response').textContent=id==='api'?JSON.stringify(last,null,2):'# DEMO ONLY\n'+['accepted','accepted_difficulty','rejected','stale','verified_per_min'].filter(k=>Number.isFinite(s[k])).map(k=>'g1_'+k+' '+s[k]).join('\n');
    };
}

let expiry;
let writing=false, last=null, dirty=false, pendingUntil=0, sequence=0;
const states={STANDBY:'Standby',IDLE:'Idle',STARTING:'Starting',STOPPING:'Stopping',
    COMPUTE_INHIBITED:'Compute held',RAILS_REDUCED:'Power reduced',COOLING_DOWN:'Cooling down',
    FAULT:'Fault',MINING:'Service active'};
function controls(){
    const n=last?.native;
    const wait=writing || !last || last.busy!==false || Date.now()<pendingUntil;
    for(const b of buttons){
        const op=b.dataset.op;
        const legal=op==='stop' ? ['MINING','FAULT','IDLE'] :
            op==='restart' ? ['MINING'] : ['IDLE','STANDBY','COOLING_DOWN'];
        b.disabled=wait || !n?.configured || !legal.includes(last?.state) ||
            (op==='start' && n?.ready!==true) || (op==='restart' && n?.reason!=='service_active');
    }
    boot.querySelector('button').disabled=boot.elements.value.disabled=wait || !n?.configured || !!n.temporary;
    pool.querySelector('button').disabled=wait;
}
function draw(d){
    const n=d.native||{}, s=n.sample||{}, g=d.guard, r=d.regulator_bus;
    const active=d.state==='MINING' && n.running===true;
    const valid=kind=>active && s[kind+'_valid']===true && Number.isFinite(s[kind+'_age_s']) &&
        s[kind+'_age_s']>=0 && (kind!=='sensor'||s.sensor_age_s<=1) && (kind!=='fan'||s.fan_age_s<12);
    const age=k=>valid(k)?'At capture · '+num(s[k+'_age_s'],' s old'):s[k+'_valid']===false?'Invalid':missing;
    byId('state').textContent=states[d.state]||'State unavailable';
    const warnings=[];
    if(active && g?.temperature==='other_owner')warnings.push('The native engine is responsible for temperature protection.');
    if(n.temporary)warnings.push('Temporary RAM handoff. Boot policy is locked.');
    more(d,active,s,n);
    if(d.busy) warnings.push('Transition in progress.');
    if(!g && d.state) warnings.push('Guard status unavailable.');
    if(d.state==='FAULT') warnings.push(label(d.detail?.note));
    const reasons={engine_fault:'Engine fault latched. Review the event log.',handoff_unconfigured:'Native hardware handoff is not configured.',
        sample_unavailable:'Native sample missing or expired.',power_unavailable:'Power status unavailable.',
        guard_stale:'Guard heartbeat expired.',standby_required:'Waiting for verified standby.',
        engine_unqualified:'Native engine is awaiting hardware qualification.'};
    if(Object.hasOwn(reasons,n.reason))warnings.push(reasons[n.reason]);
    if(active) warnings.push(s.verified_per_min>0 ? 'Rates are averages for this mining session.' : 'Waiting for evidence of productive work.');
    else if(d.state==='MINING') warnings.push('The native service is not confirmed active.');
    byId('hint').textContent=warnings.join(' ');
    byId('work').textContent=active ? num(s.accepted_difficulty_per_min) : '—';
    byId('rate').textContent=active ? num(s.verified_per_min) : '—';
    const w=d.tuned_window||{};
    if(byId('tuned-window')) table('tuned-window',[
        ['Last observation age',num(w.sample_age_seconds,' s')],
        ['Window average · inferred',num(w.inferred_graphs_per_second,' graphs/s')],
        ['Covered time',num(w.covered_seconds,' s')],
        ['Interval coverage',Number.isFinite(w.coverage_ratio)?num(100*w.coverage_ratio,'%'):missing],
        ['Excluded intervals',num(w.excluded_intervals)],['Counter decreases',num(w.counter_decreases)],
        ['Confirmed recoveries',num(w.recoveries)],['Received proof frames',num(w.frames)],
        ['ACK writes',num(w.ack_writes)],['Duplicates',num(w.duplicates)],
        ['Submitted',num(w.sent)],['Accepted',num(w.accepted)],
        ['Rejected including stale',num(w.rejected_incl_stale)],['Stale',num(w.stale)],
        ['Unresolved submissions',num(w.unknown)]
    ]);
    table('mining',[
        ['Native service',yes(n.running,'Running','Stopped')],
        ['Pool connection',active?yes(s.pool_connected,'Connected','Disconnected'):missing],
        ['Pool endpoint',label(s.pool_host)],
        ['Proof age at capture',active?num(s.last_verified_age_s,' s'):'—'],
        ['Accepted shares',num(s.accepted)],['Accepted difficulty',num(s.accepted_difficulty)],
        ['Rejected shares',num(s.rejected)],['Stale shares',num(s.stale)],['Unconfirmed submissions',num(s.unknown)]
    ]);
    const guardAge=Number.isFinite(n.uptime) && Number.isFinite(g?.uptime)?n.uptime-g.uptime:null;
    const guardFresh=guardAge!==null && guardAge>=0 && guardAge<=15;
    const detailAge=Number.isFinite(n.uptime) && Number.isFinite(d.detail?.uptime)?n.uptime-d.detail.uptime:null;
    const detailFresh=detailAge!==null && detailAge>=0 && detailAge<=15;
    const tach=i=>{
        if(valid('fan')) return num(s.fan_rpm?.[i],' RPM');
        const raw=g?.tach?.[i];
        return active && guardFresh && raw>0 ? num(raw,' RPM')+' · unverified cache' : missing;
    };
    table('telemetry',[
        ['Active profile',label(s.profile)],['DDR clock',num(s.ddr_mhz,' MHz')],['ASIC clock',num(s.asic_mhz,' MHz')],
        ['Core target',d.state==='MINING'?num(s.core_target_mv,' mV'):detailFresh?num(d.detail?.core_target_mv,' mV'):missing],
        ['Core reading',valid('rail')?num(s.core_mv,' mV'):missing],['Rail sample',age('rail')],
        ['G22 sensor code',valid('sensor') && !d.detail?.g22_in_reset?num(s.temperature_code):missing],
        ['Sensor sample',d.detail?.g22_in_reset?'G22 in reset':age('sensor')],
        ['Guard thermal coverage',guardFresh?label(g?.temperature):missing],
        ['Guard sensor code',active && guardFresh && g?.temperature==='watched' && g?.temperature_watched===true && g?.sensor_code>0?num(g.sensor_code)+' · age unknown':missing],
        ['Regulator bus failures',num(r?.failed)]
    ]);
    table('fans',[
        ['Cooling mode',label(s.cooling_mode)],['Guard full cooling',guardFresh?yes(g?.full_cooling):missing],
        ['Fan sample',age('fan')],
        ...[0,1,2,3].map(i=>['Fan '+(i+1),tach(i)])
    ]);
    table('diagnostics',[
        ['Firmware',label(s.version)],['Hardware owner',label(s.owner)],['Guard',label(g?.mode)],
        ['Guard update age',num(guardAge,' s')],['Last guard stop',label(g?.last_stop)],['Boot policy',label(d.startup)],
        ['Fault',label(s.fault)],['Recovered regulator transactions',num(r?.recovered)]
    ]);
    const events=Array.isArray(d.history)?d.history.slice().sort((a,b)=>b.uptime-a.uptime).slice(0,50):[];
    byId('events').replaceChildren(...(events.length?events.map(e=>node('li',num(e.uptime,' s')+' · '+label(e.event))):[node('li','No history available.')]));
    if(!dirty && d.startup) boot.elements.value.value=d.startup;
    controls();
}
const endpoint='/cgi-bin/g1-native?';
async function request(path,body) {
    const options={cache:'no-store',credentials:'same-origin',redirect:'error'};
    if(body)Object.assign(options,{method:'POST',body,headers:{'Content-Type':'application/x-www-form-urlencoded','X-G1-Native':'1'}});
    const abort=new AbortController();
    const timeout=setTimeout(()=>abort.abort(),8000);
    try{
        const response=await fetch(endpoint+path,{...options,signal:abort.signal});
        if(response.status===401){pool.reset();throw Error('Sign in again through Admin.');}
        if(response.status===409)throw Error('Check the numeric address and any pending proposal.');
        if(!response.ok)throw Error('Request failed. Check supervisor status.');
        return await response.json();
    }finally{clearTimeout(timeout);}
}
async function refresh(){
    const id=++sequence;
    try{
        const d=await request('status');
        if(id!==sequence)return;
        if(d.api!==1 || !d.native)throw Error('Unsupported status response.');
        last=d;
        clearTimeout(expiry);
        expiry=setTimeout(()=>{
            if(last!==d)return;
            last=null;
            draw({});
            byId('updated').textContent='Status expired. Waiting for a fresh sample…';
        },5000);
        draw(d);
        byId('updated').textContent='Updated '+new Date().toLocaleTimeString();
    }catch(e){
        if(id!==sequence)return;
        last=null;
        draw({});
        byId('updated').textContent='Offline · '+e.message;
    }
}
async function send(body,form){
    if(writing || !last)return;
    const out=form?.querySelector('output')||byId('feedback');
    writing=true;
    controls();
    out.textContent='Sending…';
    try{
        const result=await request(form===pool?'pool':'command',body);
        if(form===pool && result.staged){if(!demo)pool.reset();out.textContent=demo?'Demo pool selected.':'Proposal staged. Active configuration unchanged.';}
        else if(form===boot && result.saved){dirty=false;out.textContent='Boot policy saved.';}
        else if(!form && result.requested){pendingUntil=Date.now()+(demo?1500:5000);out.textContent='Request sent. Verify the state and event log.';}
        else throw Error('Unexpected response. Check supervisor status.');
    }catch(e){out.textContent=e.message;}
    finally{writing=false;await refresh();}
}
for(const b of buttons)b.onclick=()=>{
    if(confirm(b.textContent+(demo?' in this preview?':' on this G1 Mini?')))send('action='+b.dataset.op);
};
boot.onchange=()=>{dirty=true;};
boot.onsubmit=e=>{
    e.preventDefault();
    if(confirm('Change the next boot to '+boot.elements.value.value+'?'))send('action=startup&value='+boot.elements.value.value,boot);
};
pool.onsubmit=e=>{
    e.preventDefault();
    const body=new URLSearchParams(new FormData(pool));
    body.set('action','propose_pool');
    send(body.toString(),pool);
};
function mark(){
    for(const a of document.querySelectorAll('nav a')){
        if(a.hash===(location.hash||'#overview'))a.setAttribute('aria-current','location');
        else a.removeAttribute('aria-current');
    }
}
window.addEventListener('hashchange',mark);
mark();
document.addEventListener('visibilitychange',()=>{
    ++sequence;
    last=null;
    draw({});
    if(!document.hidden)refresh();
});
draw({});
(async function poll(){
    if(!document.hidden)await refresh();
    setTimeout(poll,3000);
})();
