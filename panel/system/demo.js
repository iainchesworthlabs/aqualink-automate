// Mocked pool data for the web interface, and a timing run with ?bench. Never connects to a real server.
// ?lite turns off blur, shadows, and animation, to compare the cost of the effects.
(()=>{const BUILD={version:'0.0.0',commit:'',date:''}; // finish-root.sh fills this in.
const now=()=>Math.floor(Date.now()/1000),T=c=>({celsius:c,fahrenheit:Math.round(c*1.8+32),last_updated:now(),stale:false});
const B=[['Filter Pump','Pump','Running'],['Spa Mode','Auxillary','Off'],['Pool Light','Auxillary','On'],['Swim Jet','Auxillary','Off'],['Spa Jets','Auxillary','Off'],['Spillway','Spillover','Off'],['Blower','Auxillary','Off'],['Pool Heat','Heater','Enabled'],['Spa Heat','Heater','Off']].map(([l,t,s],i)=>({id:'b'+i,label:l,display_label:l,status:s,device_type:t,controllable:true}));
const q0=new URLSearchParams(location.search),only=q0.get('body'),spaT=+(q0.get('spa')||36);let spaOn=q0.has('spa');
const swg={generating_percent:50,generating_reason:'Generating',duty_cycle:50,pool_setpoint_percent:45,spa_setpoint_percent:50,setpoint_percent:45,setpoints_cached:false,status:'Generating',health:'Ok',health_flags:['Ok']};
const api={'/api/auth/me':()=>({posture:'disabled',id:'anonymous',username:'',authenticated:false,groups:[],entitlements:[]}),'/api/auth/check':()=>({authenticated:true}),'/api/version':()=>({software_version:{name:'Aqualink Automate',version:BUILD.version,description:'Control Jandy Aqualink RS pool equipment via common IoT integrations',homepage:'https://github.com/iainchesworthlabs/aqualink-automate'},git_info:{commit_sha1:BUILD.commit,commit_date:BUILD.date,uncommitted_changes:false},uptime_seconds:9000}),'/api/preferences':()=>({temperature_units:'Celsius',ui:{simple:{confirmed:!new URLSearchParams(location.search).has('setup')}}}),'/api/equipment/buttons':()=>({buttons:B}),'/api/health/detailed':()=>({ready:true,status:'ok',uptime_seconds:9000,checks:{configuration:{ready:true,status:'ok',mode:'Normal',pool_configuration:'DualBody_SharedEquipment',system_board:'RS-8 Combo'},equipment:{status:'ok',device_count:B.length},mqtt:{enabled:false},serial:{status:'ok'}}}),
'/api/health':()=>({status:'ok',uptime_seconds:9000}),'/api/history/series':()=>[],'/api/alerts':()=>({alerts:[]}),
'/api/equipment':()=>({temperatures:{pool:T(28),spa:T(spaT),air:T(24),pool_setpoint:T(28),spa_setpoint:T(38),staleness_threshold_seconds:600},chemistry:{salt_ppm:+(q0.get('salt')||3200),orp_mv:+q0.get('orp')||null,ph:+q0.get('ph')||null,chlorinator:swg},configuration:{pool_configuration:'DualBody_SharedEquipment',bodies:[{id:'Pool',label:'Pool',is_active:!spaOn,temperature:T(28),setpoint:T(28)},{id:'Spa',label:'Spa',is_active:spaOn,temperature:T(spaT),setpoint:T(38)}].filter(b=>!only||b.id===only)},devices:{},stats:{},version:{model_number:'RS-8 Combo',fw_revision:'REV T'}})};
let sock;const send=(type,payload)=>sock&&sock.onmessage&&sock.onmessage({data:JSON.stringify({type,payload})});
window.fetch=(u,o)=>{const p=new URL(u,location.href).pathname;let d=api[p]&&api[p](),st=d?200:404;
 const m=/^\/api\/equipment\/buttons\/(b\d)$/.exec(p);if(m&&o&&o.method==='POST'){const b=B[+m[1][1]];b.status=/On|Running|Enabled/.test(b.status)?'Off':b.device_type==='Pump'?'Running':'On';const command_id='demo'+Math.random();d={id:b.id,status:b.status,command:'toggled',command_id};st=200;setTimeout(()=>{send('ButtonStateChange',{button_id:b.id,status:b.status,label:b.label});send('CommandOutcome',{command_id,state:'Applied'})},400)}
 const body=()=>JSON.parse(o.body),later=(type,f)=>{const command_id='demo'+Math.random();d={command_id,status:'accepted'};st=200;setTimeout(()=>{send(type,f());send('CommandOutcome',{command_id,state:'Applied'})},1500)};
 if(o&&o.method==='POST'&&p==='/api/equipment/circulation'){const on=body().mode==='spa';later('CirculationUpdate',()=>{spaOn=on;return{bodies:[{id:'Pool',is_active:!on},{id:'Spa',is_active:on}]}})}
 if(o&&o.method==='POST'&&p==='/api/equipment/heater'){const{body:w,enable}=body(),b=B.find(x=>x.label.toLowerCase()===w+' heat');if(b)later('ButtonStateChange',()=>{b.status=enable?'Heating':'Off';return{button_id:b.id,status:b.status,label:b.label}})}
 if(o&&o.method==='POST'&&p==='/api/equipment/setpoints'){const v=body();d={};for(const k in v)d[k]={status:'success',celsius:v[k]};st=200}
 if(o&&o.method==='PUT'&&p==='/api/preferences'){d={};st=200}
 return Promise.resolve(new Response(JSON.stringify(d||{error:'Example data does not have this function.'}),{status:st,headers:{'content-type':'application/json'}}))};
class WS extends EventTarget{constructor(u){super();this.readyState=0;setTimeout(()=>{this.readyState=1;this.onopen&&this.onopen({});if(/equipment$/.test(u)){sock=this;send('SystemStateUpdate',{state:'ready',pool_configuration:'DualBody_SharedEquipment',equipment_mode:'Normal',alerts:[]})}},50)}send(){}close(){this.readyState=3}}
WS.OPEN=1;WS.CONNECTING=0;WS.CLOSING=2;WS.CLOSED=3;window.WebSocket=WS;
const q=location.search;
// The bar says that the data is not real, and opens the setup of the panel. The parts that need a real app are not there.
addEventListener('DOMContentLoaded',()=>{const css=document.createElement('style');
 css.textContent='body{padding-bottom:60px!important}.simple-view{min-height:calc(100vh - 60px)!important}#settings-app-setup,[\\@click*="admin:open"]{display:none!important}#example-data{position:fixed;inset:auto 0 0 0;z-index:900;display:flex;align-items:center;justify-content:center;gap:20px;height:60px;background:#92400e;color:#fff;font:600 17px system-ui}#example-data button{padding:9px 20px;border:0;border-radius:99px;background:#fff;color:#92400e;font:inherit}';
 document.head.appendChild(css);
 const bar=document.createElement('div'),text=document.createElement('span'),button=document.createElement('button');
 bar.id='example-data';bar.append(text);
 const panel=window.webkit&&window.webkit.messageHandlers&&window.webkit.messageHandlers.panel;
 if(panel){bar.append(button);button.onclick=()=>panel.postMessage({setup:true})}
 const label=()=>{text.textContent=window.AquaI18n.t('wallpanel.example_data');button.textContent=window.AquaI18n.t('wallpanel.connect')};
 const follow=()=>window.Alpine.effect(()=>{window.Alpine.store('i18n').locale;label()});
 if(window.Alpine&&window.Alpine.store('i18n'))follow();else document.addEventListener('alpine:initialized',follow);
 document.body.appendChild(bar)});
if(/lite/.test(q)){const s=document.createElement('style');s.textContent='*{backdrop-filter:none!important;-webkit-backdrop-filter:none!important;box-shadow:none!important;animation:none!important;transition:none!important}';document.head.appendChild(s)}
const log=(k,v)=>{const m='TRIAL '+k+' '+JSON.stringify(v);console.log(m);const x=new XMLHttpRequest();x.open('POST','/trial-log');x.send(m)},wait=t=>new Promise(r=>setTimeout(r,t));
const frames=(ms,f)=>new Promise(r=>{const d=[];let t0=performance.now(),l=t0;const k=t=>{d.push(t-l);l=t;f&&f(t-t0);t-t0<ms?requestAnimationFrame(k):r(st(d.slice(1)))};requestAnimationFrame(k)});
const st=d=>{if(!d.length)return{n:0};d=d.slice().sort((a,b)=>a-b);const p=x=>+d[Math.min(d.length-1,Math.floor(d.length*x))].toFixed(1);return{n:d.length,p50:p(.5),p95:p(.95),max:p(1),over34:d.filter(x=>x>34).length}};
const paint=f=>new Promise(r=>{const t=performance.now();f();requestAnimationFrame(()=>requestAnimationFrame(()=>r(performance.now()-t)))});
const errs=[];addEventListener('error',e=>errs.push(e.message));
(async()=>{while(!/28.?°/.test(document.body?document.body.innerText:''))await wait(50);
 log('visible_ms',Math.round(performance.now()));if(!/bench/.test(q))return;if(document.readyState!=='complete')await new Promise(r=>addEventListener('load',r));
 const n=performance.getEntriesByType('navigation')[0]||{};log('nav',{dcl:Math.round(n.domContentLoadedEventEnd),load:Math.round(n.loadEventStart),fcp:Math.round((performance.getEntriesByName('first-contentful-paint')[0]||{}).startTime),w:innerWidth,h:innerHeight,ua:navigator.userAgent});
 await wait(3000);log('idle',await frames(4000));
 const sc=document.scrollingElement,H=sc.scrollHeight-innerHeight;log('scroll',await frames(6000,t=>scrollTo(0,H*(.5-.5*Math.cos(t/700)))));log('scroll_height',H);scrollTo(0,0);await wait(500);
 let u=[];for(let i=0;i<20;i++){u.push(await paint(()=>send('TemperatureUpdate',{pool_temp:T(27+i%3),spa_temp:T(35+i%3),air_temp:T(20+i%5)})));await wait(150)}log('update_ms',st(u));
 u=[];for(let i=0;i<10;i++){u.push(await paint(()=>send('ButtonStateChange',{button_id:'b3',status:i%2?'Off':'On',label:'Swim Jet'})));await wait(200)}log('button_ms',st(u));
 for(const n of['route_','again_'])for(const r of['detailed','trends','schedules','settings','dashboard']){log(n+r,Math.round(await paint(()=>{location.hash=r})));await wait(1500)}
 log('errors',errs.slice(0,5));log('done',performance.memory?Math.round(performance.memory.usedJSHeapSize/1048576)+'MB':'')})()})();
