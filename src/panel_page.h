#pragma once
// Served directly from flash. All rendering and updates occur in the browser.
static const char PANEL_PAGE[] = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover"><title>T-Watch Ultra Panel</title><link rel="icon" href="data:,">
<style>
:root{color-scheme:dark;--bg:#0b1118;--card:#14212d;--text:#e6edf4;--muted:#9bb0c2;--accent:#20d6b7}*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--text);font:15px system-ui,sans-serif}header{padding:18px 24px;border-bottom:1px solid #324252;display:flex;justify-content:space-between;align-items:center;gap:12px}h1{font-size:20px;margin:0}h2{font-size:18px;color:var(--accent);margin-top:0}main{max-width:1120px;margin:auto;padding:20px}.card{background:var(--card);border:1px solid #30404f;border-radius:12px;padding:18px;margin:12px 0}button,input,select,textarea{font:inherit;background:#101a24;color:var(--text);border:1px solid #42576b;border-radius:6px;padding:9px;margin:4px}button{cursor:pointer}button:hover{border-color:var(--accent)}button:disabled{opacity:.45;cursor:default}nav{display:flex;flex-wrap:wrap;gap:4px}nav button.active{background:#12483e;border-color:var(--accent)}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:12px}.muted{color:var(--muted)}table{width:100%;border-collapse:collapse}th,td{text-align:left;padding:9px;border-bottom:1px solid #30404f;overflow-wrap:anywhere}th{color:var(--muted)}textarea{width:100%;min-height:360px;font:13px monospace}#message{min-height:24px;color:#ffd08a}.face{width:220px;height:250px;border:8px solid #354658;border-radius:40px;background:#050a0c;display:flex;flex-direction:column;align-items:center;justify-content:center;margin:auto}.face strong{font-size:36px;color:white}.face p{color:var(--accent)}.row{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap}label{display:block;margin:9px 0}.danger{color:#ffafaa}[hidden]{display:none!important}pre{white-space:pre-wrap;overflow-wrap:anywhere}

main{max-width:1440px}#app{display:grid;grid-template-columns:210px minmax(0,1fr);gap:18px;align-items:start}#tabs{position:sticky;top:12px;display:flex;flex-direction:column;align-items:stretch;gap:3px;padding:8px;background:var(--card);border:1px solid #30404f;border-radius:10px;max-height:85vh;overflow:auto}#tabs button{text-align:left;margin:0}#tabs h3{font-size:11px;text-transform:uppercase;letter-spacing:.09em;color:var(--muted);margin:12px 8px 4px}#view{margin:0;min-width:0;overflow-x:auto}.metric{padding:14px;border:1px solid #30404f;border-radius:10px;background:#101a24}.metric strong{font-size:22px;display:block;margin-top:6px}.order-row{display:flex;align-items:center;gap:6px;border-bottom:1px solid #30404f;padding:4px}.order-row span{flex:1}.order-row[draggable="true"]{cursor:grab}progress{width:100%;accent-color:var(--accent)}@media(max-width:720px){main{padding:8px}header{padding:10px;flex-wrap:wrap}#app{display:block}#tabs{position:static;flex-direction:row;max-height:none;overflow-x:auto;flex-wrap:nowrap;margin-bottom:10px}#tabs button{white-space:nowrap}#tabs h3{display:none}#view{padding:10px}.grid{grid-template-columns:repeat(auto-fit,minmax(145px,1fr))}th,td{padding:6px}}

/* The browser owns layout; no external assets, fonts or JS dependencies. */
:root{--bg:#0b1018;--card:#131d29;--text:#edf3fa;--muted:#9eafc2;--accent:#45dfbf}
body{font:14px system-ui,sans-serif}header{position:sticky;top:0;z-index:4;background:#0e1722;padding:12px 22px;min-height:60px}header h1{letter-spacing:.02em;font-size:18px}main{max-width:1560px;padding:16px 22px}#app{grid-template-columns:244px minmax(0,1fr);gap:18px}#tabs{position:sticky;top:76px;max-height:calc(100vh - 96px);overscroll-behavior:contain;overflow-y:auto;padding:12px;scrollbar-width:thin;background:#101a25}#tabs details{border-bottom:1px solid #263545;padding-bottom:7px;margin-bottom:3px}#tabs summary{cursor:pointer;padding:9px 7px;font-size:12px;text-transform:uppercase;letter-spacing:.06em;color:var(--muted);font-weight:650}#tabs button{display:block;width:100%;border:1px solid transparent;background:transparent;padding:9px 12px;margin:2px 0;color:var(--text)}#tabs button:hover,#tabs button:focus-visible{background:#1c2e3c;border-color:#41645f}#tabs button.active{background:#153e36;border-color:#2a8d78;color:#8df6d9}#view{min-height:65vh;padding:22px;border-radius:14px}#view h2{font-size:23px;color:var(--text);border-bottom:1px solid #293847;padding-bottom:12px}#message{font-size:13px;padding:4px 6px}#login{max-width:520px;margin:7vh auto;padding:28px}#login label{display:grid;gap:6px;margin:14px 0}#login input{width:100%;margin:0}#login button{margin:12px 0 0;width:100%;background:#194d40;border-color:var(--accent);font-weight:650}button{transition:background .12s}button:hover{background:#26394a}.row{border-bottom:1px solid #263545;padding:6px 0}.metric{background:#0f1924;border-color:#2c3d4d}table th{background:#101b27}table tr:hover td{background:#192736}#menu-toggle{display:none}
@media(max-width:720px){header{position:static}main{padding:10px}#app{display:block}#menu-toggle{display:block;width:100%;text-align:left;margin:0 0 8px}#tabs{position:static;max-height:50vh;display:none;overflow-y:auto;flex-direction:column;margin-bottom:12px}#tabs.expanded{display:flex}#view{padding:14px;min-height:55vh}#login{margin:5vh auto;padding:18px}}
/* Mobile-first interaction: drawer, touch targets and stacked records. */
button:focus-visible,input:focus-visible,select:focus-visible,textarea:focus-visible,summary:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
#drawer{display:contents}#drawer-head,#menu-backdrop{display:none}#view>*{max-width:100%}#view input,#view select,#view textarea{max-width:100%;min-width:0}#view pre{overflow-wrap:anywhere}#view .row label{margin:0}#view table{table-layout:auto}td .cell-value{min-width:0;overflow-wrap:anywhere}#view canvas{margin:12px auto}#screen-controls{display:flex;flex-wrap:wrap;gap:4px;justify-content:center}#menu-toggle{display:none}
@media(max-width:820px){
 body{font-size:15px}header{position:sticky;top:0;z-index:6;display:grid;grid-template-columns:minmax(0,1fr) auto;gap:4px 8px;padding:max(8px,env(safe-area-inset-top)) max(12px,env(safe-area-inset-right)) 8px max(12px,env(safe-area-inset-left));min-height:0}
 header h1{font-size:17px;grid-column:1/-1}#connection{grid-column:1/-1;font-size:12px}#menu-toggle:not([hidden]){display:block;width:auto;min-width:0;text-align:left;margin:2px 0 0;grid-column:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}#stop{grid-column:2;margin:2px 0 0;font-size:13px}
 main{padding:8px max(8px,env(safe-area-inset-right)) max(14px,env(safe-area-inset-bottom)) max(8px,env(safe-area-inset-left))}#app{display:block}#view{padding:12px;min-height:0;overflow:visible;border-radius:10px}#view h2{font-size:21px;padding-bottom:9px;margin-bottom:12px}#message{min-height:0;padding:2px 4px;overflow-wrap:anywhere}#login{margin:16px auto;padding:18px}
 #drawer{display:none;position:fixed;inset:0 auto 0 0;width:min(87vw,340px);height:100%;height:100dvh;z-index:12;background:#101a25;box-shadow:6px 0 24px #0009;flex-direction:column;padding-top:env(safe-area-inset-top);padding-left:env(safe-area-inset-left);padding-bottom:env(safe-area-inset-bottom)}
 #drawer.expanded{display:flex}#drawer-head{display:flex;align-items:center;justify-content:space-between;padding:8px 12px;border-bottom:1px solid #30404f;color:var(--accent)}#menu-close{margin:0}#menu-backdrop:not([hidden]){display:block;position:fixed;inset:0;width:100%;height:100%;margin:0;border:0;border-radius:0;background:#000a;z-index:11}body.menu-open{overflow:hidden}
 #tabs{display:flex;position:static;flex:1;min-height:0;max-height:none;flex-direction:column;flex-wrap:nowrap;overflow-y:auto;overflow-x:hidden;overscroll-behavior:contain;border:0;border-radius:0;padding:8px 12px;margin:0}#tabs summary{min-height:44px;display:list-item;padding:14px 8px}#tabs button{white-space:normal;min-height:46px}
 button,input,select,textarea{font-size:16px;min-height:44px;max-width:100%;margin:3px}button{white-space:normal;overflow-wrap:anywhere}input[type=checkbox]{width:24px;height:24px;min-height:24px;margin:10px;accent-color:var(--accent)}input[type=range]{margin:0;width:100%}input[type=file]{width:100%;overflow:hidden}
 .row{display:grid;grid-template-columns:minmax(0,1fr);gap:4px;padding:9px 0} .row>input:not([type=checkbox]),.row>select,.row>textarea{width:100%;margin:0} .row>input[type=checkbox]{justify-self:start}
 .grid{grid-template-columns:repeat(auto-fit,minmax(min(100%,145px),1fr));gap:8px}.metric{padding:10px;min-width:0}.metric strong{font-size:19px;overflow-wrap:anywhere}.face{max-width:100%}.order-row{flex-wrap:wrap}.order-row span{min-width:120px;overflow-wrap:anywhere}
 table.responsive{display:block;width:100%;border-collapse:separate}table.responsive thead{position:absolute;width:1px;height:1px;padding:0;margin:-1px;overflow:hidden;clip-path:inset(50%);white-space:nowrap}table.responsive tbody{display:grid;gap:9px}table.responsive tbody tr{display:grid;min-width:0;border:1px solid #30404f;background:#101a25;border-radius:9px;overflow:hidden;padding:7px 10px}
 table.responsive td{display:grid;grid-template-columns:minmax(78px,32%) minmax(0,1fr);align-items:center;gap:8px;padding:6px 0;border-bottom:1px solid #263545;min-width:0}table.responsive td::before{content:attr(data-label);color:var(--muted);font-size:12px;font-weight:600;overflow-wrap:anywhere}table.responsive td:last-child{border-bottom:0}table.responsive td.actions{grid-template-columns:1fr;gap:2px}table.responsive td.actions .cell-value button{max-width:100%}table.responsive td .cell-value input,table.responsive td .cell-value select{max-width:100%}table.responsive td .cell-value select{width:100%;margin:0}
 #screen-controls{display:grid;grid-template-columns:repeat(2,minmax(0,1fr));gap:5px}#screen-controls button{margin:0}#view textarea{min-height:220px}
}
@media(max-width:360px){.grid{grid-template-columns:minmax(0,1fr)}#view{padding:10px}header h1{font-size:15px}}
/* Remote controls follow the watch's physical button positions. */
.watch-stage{display:grid;grid-template-columns:clamp(42px,12vw,60px) minmax(0,410px);grid-template-rows:auto auto;gap:6px 8px;max-width:478px;width:100%;margin:10px auto;align-items:center}
.watch-side{align-self:stretch;display:flex;flex-direction:column;justify-content:space-between;padding:20% 0 35%;gap:6px}
.watch-stage button{margin:0;min-height:44px;padding:7px 2px;font-size:12px;font-weight:650;white-space:normal;background:#172937;border-color:#40576b}
.watch-stage .watch-home{grid-column:2;justify-self:center;min-width:100px;padding:8px 20px}
#view .watch-stage canvas{width:100%;height:auto;aspect-ratio:410/502;margin:0;background:#000;border-radius:20%;touch-action:none;user-select:none}
@media(max-width:480px){.watch-stage{gap:5px;grid-template-columns:44px minmax(0,1fr)}.watch-stage button{font-size:11px}}
/* One vertical navigation column at every viewport; no flex wrapping. */
#tabs{display:block;overflow-y:auto;overflow-x:hidden;min-width:0;max-height:calc(100dvh - 96px)}
#tabs details{display:block;width:100%}#tabs button{width:100%;white-space:normal;overflow-wrap:anywhere}
#tabs summary{position:sticky;top:0;background:#101a25;z-index:1}
#view .row{display:grid;grid-template-columns:minmax(120px,190px) minmax(0,340px);justify-content:start;gap:8px 16px;align-items:center;padding:9px 0}
#view .row>label{color:var(--muted);overflow-wrap:anywhere}#view .row>input,#view .row>select,#view .row>textarea{width:100%;margin:0}
#view .row>input[type=checkbox]{width:24px;height:24px;justify-self:start}
#view .row>span,#view .row>strong{overflow-wrap:anywhere;min-width:0}#view .row>input[type=range]{width:100%}
#view .metric strong{margin-top:3px}#view .grid{max-width:780px;grid-template-columns:repeat(auto-fit,minmax(min(100%,180px),1fr))}#view .compact-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,200px),1fr));gap:8px;max-width:740px}
#view .subnav{display:flex;gap:6px;flex-wrap:wrap;margin:0 0 12px}#view .subnav button{margin:0}
#view .section-note{max-width:660px;color:var(--muted)}
@media(max-width:820px){#tabs{flex:1;min-height:0;max-height:none}#view .row{grid-template-columns:minmax(92px,42%) minmax(0,1fr);gap:8px}#view .row>label{font-size:14px}#view .row>textarea{grid-column:1/-1}#view .row>input[type=file]{grid-column:1/-1}}
@media(max-width:360px){#view .row{grid-template-columns:minmax(82px,40%) minmax(0,1fr);gap:6px}#view .row>select{font-size:14px;padding:6px}}
/* Tools Manager sort header and draft indicators. */
#view .tool-policy th button{margin:0;padding:4px 7px;text-align:left;font-weight:650}
#view .tool-policy td input[type=checkbox]{accent-color:var(--accent);width:20px;height:20px;vertical-align:middle}
@media(max-width:820px){#view .tool-policy td input[type=checkbox]{width:24px;height:24px}}

/* Compact layout editor, with tap-sized controls and no horizontal overflow. */
.layout-editor{max-width:620px}.layout-editor h3{margin-top:22px}.layout-editor .layout-item{display:flex;align-items:center;flex-wrap:wrap;gap:4px;border-bottom:1px solid #30404f;padding:3px 0;max-width:500px}.layout-item label{display:flex;align-items:center;gap:6px;min-width:0;max-width:260px;flex:1 1 150px;margin:0;overflow-wrap:anywhere}.layout-item input[type=checkbox],.layout-stack input[type=checkbox]{width:22px;height:22px;min-height:22px;flex:none;accent-color:var(--accent)}.layout-item button{padding:7px 10px;margin:2px;min-width:38px}.layout-field,.layout-actions{display:flex;align-items:center;flex-wrap:wrap;gap:6px;margin:8px 0;max-width:100%}.layout-field label{margin:0;min-width:110px}.layout-field input,.layout-actions select{flex:1;min-width:0;max-width:100%}.layout-stack{max-width:520px;border:1px solid #30404f;border-radius:8px;padding:9px;margin:7px 0}.layout-stack summary{cursor:pointer;font-weight:600}.layout-primary{background:#194d40;border-color:var(--accent);font-weight:650;color:#e6edf4}.layout-primary:hover{background:#226b57}.layout-actions>.layout-primary:only-child{width:min(100%,300px)}.layout-actions button{margin:2px}.layout-editor textarea{max-width:100%}
@media(max-width:700px){.layout-item label{flex-basis:125px}.layout-item button{min-height:44px}.layout-field input{flex-basis:100%}.layout-actions select{flex-basis:100%}}
.task-actions{display:flex;align-items:center;flex-wrap:wrap;gap:5px;margin-bottom:8px}.task-actions label{display:flex;align-items:center;gap:6px;margin:0}.task-running{color:#58dec4;font-weight:650}.task-actions button{margin:2px}@media(max-width:700px){.task-actions button{min-height:44px}}
#session-bar{display:flex;align-items:center;justify-content:center;flex-wrap:wrap;grid-column:1/-1;gap:4px 10px;font-variant-numeric:tabular-nums}
#extend{margin:0;padding:6px 10px;color:var(--accent);font-size:13px}
#session-prompt,#idle-prompt{width:min(380px,92vw);background:var(--card);color:var(--text);border:1px solid #426078;border-radius:14px;padding:20px}
#session-prompt::backdrop,#idle-prompt::backdrop{background:#020910ab}
#session-prompt h2{margin:0}#session-prompt p{line-height:1.5}
#session-confirm{background:var(--accent);color:var(--bg)}
#session-error{color:#ffb6ae}
</style></head><body><header><h1>T-Watch Ultra · Panel</h1><div id="session-bar"><span id="connection" class="muted">Not connected</span><button id="extend" hidden>Extend +30 min</button></div><button id="menu-toggle" hidden aria-expanded="false" aria-controls="drawer">☰ Dashboard</button><button id="stop" hidden>Stop Panel</button></header>
<dialog id="idle-prompt" aria-labelledby="idle-title">
<h2 id="idle-title">Panel paused</h2>
<p>On your watch, open Panel and tap Resume Panel. Then check the connection here.</p>
<p id="idle-time"></p><p id="idle-error" role="alert"></p>
<button id="check-session">Check connection</button><button id="leave-session">Disconnect browser</button>
</dialog>
<dialog id="session-prompt" aria-labelledby="session-title">
<h2 id="session-title">Panel session ending</h2>
<p><strong id="session-left"></strong> remaining. Extend this session by 30 minutes to keep working?</p>
<p id="session-error" role="alert"></p>
<button id="session-later" autofocus>Not now</button><button id="session-confirm">Extend +30 min</button>
</dialog>
<main><section id="login" class="card"><h2>Connect to your watch</h2><p class="muted">Verify the HTTPS certificate fingerprint on the watch. Scan the login QR on the watch, or enter your Panel credentials and six-digit pairing code.</p><label>Username<input id="username" autocomplete="username" maxlength="64"></label><label>Password<input id="password" type="password" autocomplete="current-password" maxlength="512"></label><label>Pairing code<input id="token" inputmode="numeric" pattern="[0-9]{6}" autocomplete="off" maxlength="6" placeholder="000000"></label><button id="connect">Connect securely</button></section><div id="message" role="status"></div><section id="upload-progress" class="card" hidden><strong id="upload-name"></strong><progress id="upload-bar" max="100" value="0" style="width:100%"></progress><div id="upload-detail"></div><div id="upload-retry" class="muted"></div><button id="upload-pause" type="button">Pause</button><button id="upload-cancel" type="button">Cancel upload</button></section>
<div id="app" hidden><button id="menu-backdrop" hidden aria-label="Close navigation" tabindex="-1"></button><div id="drawer"><div id="drawer-head"><strong>Navigation</strong><button id="menu-close" aria-label="Close navigation">✕</button></div><nav id="tabs" aria-label="Panel navigation"></nav></div><section id="view" class="card"></section></div></main>
<script>
'use strict';let memoryBaseline=null;let token='',tab='Dashboard',busy=false,seq=0,viewOnly=false,expiry=0,requestTail=Promise.resolve(),queued=0,rendering=false,rerender=false;
const $=s=>document.getElementById(s),view=$('view'),msg=$('message');
const node=(tag,text,cls)=>{const el=document.createElement(tag);if(text!==undefined)el.textContent=text;if(cls)el.className=cls;return el};
let sessionInfo=null;
function button(text,fn){let b=node('button',text);b.onclick=fn;return b}
let fieldId=0;
function row(label,control){let d=node('div',undefined,'row'),l=node('label',label);if(!control.id)control.id='field-'+(++fieldId);l.htmlFor=control.id;d.append(l,control);view.append(d);return d}
function valueRow(label,value){let d=node('div',undefined,'row');d.append(node('span',label,'muted'),node('strong',String(value)));view.append(d)}
function select(values,current,onchange){let s=node('select');for(let [v,t] of values){let o=node('option',t);o.value=v;s.append(o)}s.value=current;s.onchange=()=>onchange(s.value);return s}
function table(cols,rows,target=view){let t=node('table',undefined,'responsive'),head=node('thead'),h=node('tr'),body=node('tbody');for(let x of cols){let th=node('th',x);th.scope='col';h.append(th)}head.append(h);t.append(head,body);for(let r of rows){let tr=node('tr');r.forEach((v,i)=>{let d=node('td'),value=node('div',undefined,'cell-value');d.dataset.label=cols[i]||'';if(v instanceof Node){value.append(v);if(v instanceof Element&&(v.matches('button')||v.querySelector('button')))d.classList.add('actions')}else value.textContent=v;d.append(value);tr.append(d)});body.append(tr)}target.append(t);return t}
let folder='/',filePage=0,cardPage=0,vaultPage=0;
function input(label,value='',type='text'){let x=node('input');x.type=type;x.value=value;x.autocomplete='off';row(label,x);return x}
function longInput(label,value=''){let x=node('textarea');x.style.minHeight='70px';x.value=value;row(label,x);return x}
// Hold the single watch HTTPS connection until the response body is consumed.
function panelFetch(path,body,key=token,timeout=15000){
    let run=async()=>{if(!key||key!==token)throw Error('Session ended');let controller=new AbortController(),timer=setTimeout(()=>controller.abort(),timeout);
        try{let r=await fetch('/api/'+path,{method:body===undefined?'GET':'POST',headers:{'X-Panel-Token':key,'Content-Type':body instanceof Blob?'application/octet-stream':'text/plain'},body,cache:'no-store',signal:controller.signal});let bytes=await r.arrayBuffer();return new Response(r.status===204?null:bytes,{status:r.status,headers:r.headers})}
        catch(e){if(e.name==='AbortError')throw Object.assign(Error('Watch request timed out'),{transport:true});if(e instanceof TypeError)throw Object.assign(Error('Cannot reach the watch. Check Panel is still running, WiFi and your proxy.'),{transport:true});throw e}finally{clearTimeout(timer)}};
    if(queued>=3)return Promise.reject(Error("Watch busy; wait for the current request"));queued++;let next=requestTail.then(run,run).finally(()=>queued--);requestTail=next.catch(()=>{});return next;
}
function proxyError(r){return r.status===502||r.status===504?'Proxy '+r.status+' · Check the watch is running in LAN mode and the upstream uses HTTPS.':r.status===503&&(r.headers.get('content-type')||'').includes('text/html')?'Proxy 503 · Watch unavailable; check the upstream.':null}
async function request(path,body){let r=await panelFetch(path,body);let upstream=proxyError(r);if(upstream)throw Object.assign(Error(upstream),{httpStatus:r.status,transport:true});if(r.ok&&(r.headers.get('content-type')||'').includes('application/octet-stream'))return {code:r.status,value:await r.arrayBuffer()};let t=await r.text();let isJson=(r.headers.get('content-type')||'').includes('json'),v=isJson?JSON.parse(t):t;if(!r.ok){if(r.status===401)logout();if(r.status===423)showPaused();throw Object.assign(Error(v?.message||t||r.status),{httpStatus:r.status})}return {code:r.status,value:v}}
let currentJob='',transferCanceled=false,showPowerDetails=false;
async function approve(kind,target){await request('data/authorize',[kind,target].map(encodeURIComponent).join('\n'));msg.textContent='Confirm the PIN on your watch';for(let i=0;i<120;i++){await new Promise(r=>setTimeout(r,1000));let state=await api('data/approval');if(state==='granted')return;if(state!=='pending')throw Error('PIN approval denied or expired')}throw Error('PIN approval expired')}
async function job(path,...args){return jobBody(path,args.map(x=>encodeURIComponent(String(x))).join('\n'))}
async function jobBody(path,body){
    let start=await request('data/'+path,body),id=String(start.value);
    if(!/^\d+$/.test(id))throw Error('Invalid operation ID');currentJob=id;
    let verified=0;
    try{
        for(let deadline=Date.now()+120000;Date.now()<deadline;){
            if(transferCanceled)throw Error('Transfer cancelled');
            let r=await request('data/result/'+id);
            if(r.code!==202)return r.value;
            if(path==='upload/end'||path==='upload/recover'){
                const match=/^Verified (\d+)$/.exec(r.value);
                if(match&&Number(match[1])>verified){
                    verified=Number(match[1]);
                    deadline=Date.now()+120000;
                    $('upload-detail').textContent='Verified '+(verified/1048576).toFixed(1)+' MiB on SD';
                }
            }
            await new Promise(resolve=>setTimeout(resolve,verified?1000:path.startsWith('upload/chunk')||path==='upload/binary'?10:200))
        }
        throw Error('Operation expired')
    }
    catch(e){if(!e.httpStatus||e.httpStatus>=500||transferCanceled){try{await request('data/cancel',id)}catch(_){}}throw e}finally{if(currentJob===id)currentJob=''}
}
async function work(fn,refresh=true){if(busy)return;busy=true;let failure='';try{await fn();msg.textContent='Completed'}catch(e){failure=e.message;if(tab==='Saved Tags'&&e.httpStatus===403)nfcLanding();msg.textContent=failure}finally{busy=false;transferCanceled=false}if(refresh&&!failure)await render()}
function joined(p,n){return p==='/'?'/'+n:p+'/'+n}
function parent(p){return p.slice(0,p.lastIndexOf('/'))||'/'}
function base64url(buf){let s='';for(let x of new Uint8Array(buf))s+=String.fromCharCode(x);return btoa(s).replaceAll('+','-').replaceAll('/','_').replace(/=+$/,'')}
const uploadChunk=4608,downloadChunk=8192,fatMax=4294967295;
let uploadPauseRequested=false,uploadResumeRequested=false;
$('upload-pause').onclick=()=>{if(uploadPauseRequested)uploadResumeRequested=true;else{uploadPauseRequested=true;$('upload-pause').disabled=true;$('upload-detail').textContent='Pausing after queued writes'}};
$('upload-cancel').onclick=()=>{transferCanceled=true;$('upload-cancel').disabled=true;$('upload-detail').textContent='Cancelling — waiting for SD writes'};
function uploadProgress(written,total,t0,received=written,inflight=0,initial=0){
 let elapsed=Math.max(.001,(performance.now()-t0)/1000),rate=Math.max(0,written-initial)/elapsed,eta=rate>0?Math.ceil((total-written)/rate):null;
 let percent=total?Math.min(100,written/total*100):100;
 $('upload-bar').value=percent;
 $('upload-detail').textContent='Uploading '+percent.toFixed(1)+'% — '+written+' / '+total+' bytes | '+(rate/1024).toFixed(1)+' KiB/s | ETA '+(eta===null?'--':Math.floor(eta/60)+'m '+eta%60+'s')+' | Queued '+Math.max(0,received-written)+' bytes ('+inflight+'/2)';
}
async function drainBinary(report){for(let deadline=Date.now()+120000;Date.now()<deadline;){let r=await request('data/upload/status'),s=r.value;if(report)report(s);if(s.state==='failed')throw Object.assign(Error(s.error||'Binary SD write failed'),{confirmed:s.written});if(s.state==='ready')return s;await new Promise(resolve=>setTimeout(resolve,20))}throw Error('Upload drain timeout')}
async function sendBinaryFrame(frame){
 try{return (await request('data/upload/binary',frame)).value}
 catch(e){
    // The worker can fail the previous frame before this request reaches the watch.
    if(e.httpStatus===409){
      try{await drainBinary()}catch(detail){if(detail.confirmed!==undefined)throw detail}
    }
    throw e
 }
}
function transientUpload(e){return e.transport||[502,503,504].includes(e.httpStatus)}
function checkUpload(s,id){
 if(s.state==='failed')throw Object.assign(Error(s.error||'SD write failed'),{confirmed:s.written});
 if(!s.active||s.upload_id!==id)throw Error('Upload changed or ended. Check Upload recovery.');
}
async function confirmedState(id,report){
 for(let attempt=0;;attempt++){
    if(transferCanceled||!token)throw Error('Transfer cancelled');
    try{
      const s=await drainBinary(report);
      checkUpload(s,id);
      if(s.written!==s.received)throw Error('Upload byte counts disagree');
      return s
    }catch(e){
      if(!transientUpload(e)||attempt>=3)throw e;
      await new Promise(resolve=>setTimeout(resolve,500*(1<<attempt)))
    }
 }
}
async function transferFrame(frame,id,offset,end,report,onRetry=()=>{}){
 for(let attempt=0;;attempt++){
    if(transferCanceled||!token)throw Error('Transfer cancelled');
    let ack;
    try{ack=await sendBinaryFrame(frame)}
    catch(e){
        if(!transientUpload(e)&&e.httpStatus!==409)throw e;
        onRetry(e,offset);
        $('upload-detail').textContent='Checking the watch before resuming at '+offset+' bytes';
        await new Promise(resolve=>setTimeout(resolve,500*(1<<attempt)));
        const s=await confirmedState(id,report);
        if(s.written===end)return s; // reply lost after the frame arrived
        if(s.written!==offset||attempt>=3||e.httpStatus===409)throw Object.assign(e,{confirmed:s.written});
        // Only split a large request after the watch confirms no bytes were accepted.
        if(end-offset>65536)return null;
        continue // no accepted frame at this offset
    }
    checkUpload(ack,id);
    if(ack.received!==end)throw Error('Unexpected upload offset');
    report(ack);
    // Use the response as queue feedback and overlap HTTPS with SD writes.
    if(ack.inflight>=2){
        const drained=await confirmedState(id,report);
        if(drained.written!==end)throw Error('Unexpected upload offset');
        return {...drained,queueFull:true}
    }
    return ack
 }
}
const uploadCRCTable=Uint32Array.from({length:256},(_,n)=>{
 for(let b=0;b<8;b++)n=(n>>>1)^(0xedb88320&-(n&1));
 return n
});
function uploadCRCState(bytes,crc=0xffffffff){
 for(let i=0;i<bytes.length;i++)crc=(crc>>>8)^uploadCRCTable[(crc^bytes[i])&255];
 return crc
}
function uploadCRC32(bytes){return (~uploadCRCState(bytes))>>>0}
async function prefixCRC(file,end){let crc=0xffffffff;for(let off=0;off<end;off+=262144){if(transferCanceled)throw Error('Transfer cancelled');crc=uploadCRCState(new Uint8Array(await file.slice(off,Math.min(end,off+262144)).arrayBuffer()),crc)}return crc}
async function uploadFingerprint(file){
 if(!crypto.subtle)throw Error('Secure browser context required for recovery');
 let edge=65536,head,tail;
 try{head=new Uint8Array(await file.slice(0,edge).arrayBuffer());tail=new Uint8Array(await file.slice(Math.max(0,file.size-edge)).arrayBuffer())}
 catch(e){throw Error('Cannot read selected source file. Reselect it or copy it to local storage: '+e.message)}
 let prefix=new TextEncoder().encode(String(file.size)+'\n'),bytes=new Uint8Array(prefix.length+head.length+tail.length);
 bytes.set(prefix);bytes.set(head,prefix.length);bytes.set(tail,prefix.length+head.length);
 return Array.from(new Uint8Array(await crypto.subtle.digest('SHA-256',bytes)),b=>b.toString(16).padStart(2,'0')).join('');
}
async function showTransferDiagnostics(){
 let s=(await request('data/upload/status')).value,history=await job('upload/history','/');
 let summary=node('section');summary.className='card';
 summary.append(node('h3','Session counters'),node('p','Completed: '+s.completed+' | Failed: '+s.failed+' | Cancelled: '+s.cancelled),node('p','Last completed: '+s.last_size+' bytes in '+s.last_ms+' ms'),node('p','Last average rate: '+(s.last_ms?(s.last_size*1000/s.last_ms/1024).toFixed(1)+' KiB/s':'—')),node('p','Counters reset when the watch restarts. History is retained on the SD card.','muted'));
 if(s.frames||s.interruptions){
    summary.append(node('h3','Latest binary transfer'),node('p',s.frames+' verified blocks · '+s.interruptions+' interrupted receives'));
    for(const [label,value] of [['HTTPS receive',s.receive_ms],['Storage queue',s.queue_ms],['SD write',s.write_ms],['Sync and verify',s.sync_ms],['Checkpoints',s.checkpoint_ms],['Final checksum',s.verify_ms]])
        summary.append(node('p',label+' · '+value+' ms'));
    if(s.free_min<4294967295)summary.append(node('p','Minimum free internal RAM '+fmtBytes(s.free_min)+' · largest block minimum '+fmtBytes(s.largest_min)));
    summary.append(node('p','Times are cumulative and may overlap. HTTPS receive excludes connection setup.','muted'))
 }
 view.replaceChildren(node('h2','SD Manager · Transfer diagnostics'),button('Back to SD Manager',render),button('Refresh',()=>work(showTransferDiagnostics,false)),summary,node('h3','Recent transfer history'));
 let rows=String(history).split('\n').slice(1).filter(line=>/^(completed|cancelled|interrupted) \d+ \d+$/.test(line)).reverse();
 if(!rows.length){view.append(node('p','No recorded transfers.'));return}
 table(['Outcome','Bytes','Duration','Average KiB/s'],rows.map(line=>{let [outcome,bytes,ms]=line.split(' ');return [outcome,bytes,(Number(ms)/1000).toFixed(1)+' s',Number(ms)?(Number(bytes)*1000/Number(ms)/1024).toFixed(1):'—']}));
}
async function uploadFile(file,path,overwrite=false,resumeOnly=false){
 transferCanceled=false;if(file.size>fatMax)throw Error('FAT32 files must be smaller than 4 GiB');let started=false,stage='begin',offset=0,t0=performance.now(),crc=0xffffffff;
 let binary=!/^\/(settings|backups)(\/|$)/i.test(path),block=binary?65536:uploadChunk;
 uploadPauseRequested=false;uploadResumeRequested=false;
 let baseOffset=0;
 let report=s=>{if(!transferCanceled&&!uploadPauseRequested)uploadProgress(s.written,file.size,t0,s.received,s.inflight,baseOffset)};
 $('upload-progress').hidden=false;$('upload-pause').hidden=!binary;$('upload-pause').disabled=false;$('upload-pause').textContent='Pause';$('upload-name').textContent=file.name;$('upload-cancel').disabled=false;$('upload-bar').value=0;$('upload-detail').textContent='Preparing upload';
 try{if(binary){stage='source fingerprint';let fingerprint=await uploadFingerprint(file);stage='recovery lookup';try{offset=Number(await job('upload/probe',path,file.size,fingerprint));if(!Number.isSafeInteger(offset)||offset<0||offset>file.size)throw Error('Invalid recovery offset');$('upload-detail').textContent='Verifying recovered prefix';crc=await prefixCRC(file,offset);let resumed=Number(await job('upload/recover',path,file.size,fingerprint,offset,(~crc)>>>0));if(resumed!==offset)throw Error('Recovery offset changed')}catch(e){if(resumeOnly||e.message!=='No matching recovery checkpoint')throw e;stage='begin';await job('upload/begin',path,overwrite?'overwrite':'new',file.size,fingerprint);offset=0}}else await job('upload/begin',path,...(overwrite?['overwrite']:[]));started=true;t0=performance.now();
    baseOffset=offset;
    let identity=0,allowLarge=false,clean=0,retries=0;
    $('upload-retry').textContent='';
    const onRetry=(e,at)=>{
        allowLarge=false;
        const reason=e.httpStatus?'HTTP '+e.httpStatus:e.message;
        $('upload-retry').textContent='Recovery checks '+(++retries)+' | Last at '+at+' bytes | '+reason;
    };
    if(binary){
        const initial=await drainBinary(report);
        identity=initial.upload_id;
        allowLarge=initial.frame_bytes===131072;
        if(!initial.active||!identity||initial.written!==offset)throw Error('Upload changed before transfer');
    }
    stage='write';uploadProgress(offset,file.size,t0,offset,0,baseOffset);
    for(let off=offset;off<file.size;){offset=off;if(transferCanceled)throw Error('Transfer cancelled');
      if(binary){
        const startedAt=performance.now();
        let payload=new Uint8Array(await file.slice(off,off+block).arrayBuffer());
        let header=encodeURIComponent(path)+'\n'+off+'|'+uploadCRC32(payload)+'|'+identity+'\n';
        const ack=await transferFrame(new Blob([header,payload]),identity,off,off+payload.length,report,onRetry);
        if(!ack){block=65536;continue}
        crc=uploadCRCState(payload,crc);
        const elapsed=performance.now()-startedAt;
        if(elapsed>2000)allowLarge=false;
        if(ack.queueFull)allowLarge=false;
        off+=payload.length;
        clean++;
        block=allowLarge&&clean>=4?131072:65536;
        // Limit sustained payload rate without accumulating credit during stalls.
        const delay=payload.length*1000/(150*1024)-elapsed;
        if(delay>0&&off<file.size&&!transferCanceled&&!uploadPauseRequested)
            await new Promise(resolve=>setTimeout(resolve,Math.ceil(delay)));
        if(uploadPauseRequested&&!transferCanceled){await confirmedState(identity,report);let checkpoint=Number(await job('upload/pause',path));if(checkpoint!==off)throw Error('Pause checkpoint mismatch');$('upload-detail').textContent='Paused at '+checkpoint+' bytes';$('upload-pause').textContent='Resume';$('upload-pause').disabled=false;let pausedAt=performance.now();while(!uploadResumeRequested&&!transferCanceled&&token)await new Promise(resolve=>setTimeout(resolve,100));if(transferCanceled||!token)throw Error('Transfer cancelled');$('upload-pause').disabled=true;let resumed=Number(await job('upload/resume',path,checkpoint));if(resumed!==checkpoint)throw Error('Resume checkpoint mismatch');t0+=performance.now()-pausedAt;uploadPauseRequested=false;uploadResumeRequested=false;$('upload-pause').textContent='Pause';$('upload-pause').disabled=false;}
      }
      else{await job('upload/chunk64',path,off,base64url(await file.slice(off,off+block).arrayBuffer()));off+=block;uploadProgress(Math.min(off,file.size),file.size,t0)}
    }
    if(binary){let s=await confirmedState(identity,report);if(s.written!==file.size)throw Error('Confirmed SD byte count mismatch')}
    if(transferCanceled)throw Error('Transfer cancelled');
    stage='publish';offset=file.size;$('upload-pause').disabled=true;$('upload-cancel').disabled=true;$('upload-detail').textContent='Finalizing file';msg.textContent='Finalizing '+file.name+' — '+file.size+' bytes written';await job('upload/end',path,file.size,...(binary?[(~crc)>>>0]:[]));
 }catch(e){if(started&&token&&(!binary||transferCanceled)){transferCanceled=false;if(binary){try{await drainBinary()}catch(_){}}try{await job('upload/abort',path)}catch(_){}}throw Error('Upload '+stage+' at '+(e.confirmed??offset)+' bytes: '+e.message)}finally{$('upload-progress').hidden=true;uploadPauseRequested=false;uploadResumeRequested=false}
}

async function readParts(path,size,consume){for(let off=0;off<size;off+=downloadChunk){if(transferCanceled)throw Error('Transfer cancelled');let bytes=new Uint8Array(await job('read/binary',path,off));if(bytes.length!==Math.min(downloadChunk,size-off))throw Error('File changed during transfer');await consume(bytes);msg.textContent='Downloading '+Math.min(off+downloadChunk,size)+' / '+size}}
async function downloadFile(path,size){transferCanceled=false;if(size>fatMax)throw Error('File exceeds FAT32 limit');
 let name=path.split('/').pop();
 if(size>64*1024*1024){
    if(!window.showSaveFilePicker)throw Error('Large download needs browser streaming support; use USB SD otherwise');
    let handle=await window.showSaveFilePicker({suggestedName:name}),out=await handle.createWritable();
    try{await readParts(path,size,b=>out.write(b));await out.close()}catch(e){await out.abort();throw e}return;
 }
 let parts=[];await readParts(path,size,b=>parts.push(b));let url=URL.createObjectURL(new Blob(parts)),a=node('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000)
}
async function editTextFile(path,size){if(size>32768)throw Error('Text editor limit 32 KiB');let parts=[];await readParts(path,size,b=>parts.push(b));let t=new TextDecoder('utf-8',{fatal:true}).decode(await new Blob(parts).arrayBuffer());if(t.includes('\0'))throw Error('Binary file; use download instead');view.replaceChildren(node('h2','Edit '+path));let area=node('textarea');area.value=t;view.append(area,button('Save replacement',()=>{if(confirm('Overwrite '+path+'?'))work(async()=>{let f=new File([area.value],path.split('/').pop());if(f.size>32768)throw Error('Text editor limit 32 KiB');if(path==='/Settings/settings.txt')await approve('file',path);await uploadFile(f,path,true)})}),button('Cancel',render))}
let backupPage=0;
function backupsView(){
 let fw=sessionInfo||{};view.append(button('← Settings',()=>navigate('Settings')),node('p','Firmware '+(fw.firmware_version||'—')+' ('+(fw.firmware_edition||'—')+')'),node('p','Same build only. Settings, layout, tools, radio modes, Internet Access, auto-connect and time settings. Secrets and personal data are excluded. Restore requires the physical watch PIN and stops Panel.','section-note'));
 let file=node('input');file.type='file';file.accept='.twb';
 let list=node('div');let load=()=>work(async()=>{
    list.replaceChildren(node('p','Reading SD backups…','muted'));
    try{
      let data=await job('browse','/Backups',backupPage);list.replaceChildren();
      let entries=data.entries.filter(e=>!e.directory&&e.name.endsWith('.twb'));
      if(!entries.length)list.append(node('p','No backups on this page.','muted'));
      else table(['Backup','Bytes','Action'],entries.map(e=>{let b=node('div');b.append(button('Download',()=>work(()=>downloadFile('/Backups/'+e.name,e.size),false)),button('Inspect',()=>work(async()=>{alert((await api('backup/inspect',e.name)).message)},false)),button('Restore',()=>{if(confirm('Restore '+e.name+'? Approve on the watch. Panel will disconnect.'))work(async()=>{await api('backup/restore',e.name);alert('Approve the restore on the watch using its PIN. Panel will disconnect after approval.');logout()},false)}));return[e.name,e.size,b]}),list);
      if(backupPage)list.append(button('Previous',()=>{backupPage--;load()}));if(data.more)list.append(button('Next',()=>{backupPage++;load()}));
    }catch(e){list.replaceChildren(node('p','Cannot list backups: '+e.message,'danger'));throw e}
 },false);
 view.append(button('Create backup on watch',()=>work(async()=>{let result=await api('backup/create','');list.replaceChildren(node('p',result.name?'Saved '+result.name+'. Select List backups to refresh.':'Backup created. Select List backups to refresh.'))},false)),button('List backups / Refresh',()=>{backupPage=0;load()}),file,button('Upload backup',()=>work(async()=>{let f=file.files[0];if(!f||!/^[-a-zA-Z0-9_.]+\.twb$/.test(f.name)||f.name.includes('..')||f.name.startsWith('.')||f.size>12288)throw Error('Select a valid .twb file (max 12 KiB)');await uploadFile(f,'/Backups/'+f.name);list.replaceChildren(node('p','Upload complete. Select List backups to refresh.'))},false)),list);
}
async function sdPhysical(route){
 await api('sd/'+route,route==='eject'?'EJECT SD CARD':'');
 for(let i=0;i<30;i++){
   await new Promise(r=>setTimeout(r,500));let s=await api('sd/status');
   if(route==='eject'&&s.ejected){sdClipboard=null;folder='/';filePage=0;return}
   if(route==='mount'&&s.accepting){sdClipboard=null;folder='/';filePage=0;return}
   if(s.recovery)throw Error(s.recovery_reason);
   if(route==='eject'&&!s.ejecting&&!s.ejected)throw Error('Eject did not complete. Do not remove card.');
 }
 throw Error('Operation not confirmed; refresh status before removing the card');
}
async function sdMaintenance(route,body=''){
 await api('sd/'+route,body);
 for(let i=0;i<180;i++){
    let s=await api('sd/status');msg.textContent=s.status;
    if(!s.approval&&!s.busy&&!s.usage_pending){
        const summary=s.status+(s.maintenance_result?'\n'+s.maintenance_result:'');
        if(route==='initialize'&&s.status!=='Maintenance completed')throw Error(summary);
        if((route==='format'||route==='initialize')&&s.status==='Maintenance completed'){
            if(route==='format')sdClipboard=null;
            folder='/';filePage=0
        }
        alert(summary);return
    }
    await new Promise(r=>setTimeout(r,1000));
 }throw Error('Operation may still be running; refresh SD status')
}
let sdClipboard=null;
function fmtBytes(n){return n>=1073741824?(n/1073741824).toFixed(2)+' GiB':n>=1048576?(n/1048576).toFixed(1)+' MiB':n>=1024?(n/1024).toFixed(1)+' KiB':n+' B'}
async function filesView(){
 let st=await api('sd/status');if(st.usage_pending){await new Promise(r=>setTimeout(r,250));st=await api('sd/status')}if(sdClipboard&&sdClipboard.generation!==st.generation)sdClipboard=null;
 let g=node('div',undefined,'grid');g.append(metric('SD card',st.lifecycle||'Unavailable'),metric('Capacity',st.usage_valid?fmtBytes(st.total):'—'),metric('Used',st.usage_valid?fmtBytes(st.used):'—'),metric('Free',st.usage_valid?fmtBytes(Math.max(0,st.total-st.used)):'—'));if(st.flash_total)g.append(metric('Internal flash (last measured)',fmtBytes(st.flash_used)+' / '+fmtBytes(st.flash_total)));view.append(g,node('p',st.status+(st.remount?' · waiting for remount':'')),node('p','Storage jobs: '+st.queued+' queued · '+st.local_users+' open handles · '+st.completed+' completed · '+st.failed+' failed · '+st.rejected+' rejected · '+st.max_job_ms+' ms max', 'muted'));
 view.append(node('p','Generation '+st.generation+' · USB leases '+st.usb_users+' · upload reserved '+(st.upload_reserved?'yes':'no')+' · USB handover '+(st.usb_handover?'pending':'no'),'muted'));
 if(st.ejecting||st.ejected){view.append(node('p',st.ejected?'Filesystem detached. You may remove the card.':'Preparing to eject. Do not remove the card.'));if(st.ejected)view.append(button('Mount / Remount SD Card',()=>work(()=>sdPhysical('mount'))));view.append(button('Refresh status',render));return}
 if(st.recovery){view.append(node('p',st.recovery_reason+'. Automatic mounting is paused to prevent a restart loop. Check the card and use Retry SD mount directly on the watch.','danger'),button('Refresh status',render));return}
 let controls=node('div');if(st.accepting)controls.append(button('Safely Eject SD Card',()=>{if(confirm('Eject the physical SD card? Stop active SD tools and pause uploads first.'))work(()=>sdPhysical('eject'))}));controls.append(button('Refresh usage',()=>work(()=>sdMaintenance('refresh'))),button('Initialize folders',()=>work(()=>sdMaintenance('initialize'))),button('Read/write health test',()=>work(()=>sdMaintenance('check'))),button('1 MiB performance benchmark',()=>work(()=>sdMaintenance('benchmark'))));
 controls.append(st.usb?button('Unmount USB',()=>{if(confirm('Have you safely ejected the SD card from the USB host?'))work(()=>sdMaintenance('usb/unmount','HOST EJECTED'))}):button('Mount USB storage',()=>{if(confirm('The USB host gets exclusive raw card access. Approve on the watch.'))work(()=>sdMaintenance('usb/mount'))}));
 controls.append(button('Format FAT32',()=>{if(prompt('This permanently erases ALL SD data, including Vault, IDs and backups. Type ERASE SD CARD to continue:')==='ERASE SD CARD')work(()=>sdMaintenance('format','ERASE SD CARD'))}));view.append(controls);
 view.append(button('Edit protected settings file',()=>work(async()=>{await approve('file','/Settings/settings.txt');let size=await job('stat','/Settings/settings.txt');await editTextFile('/Settings/settings.txt',Number(size))},false)));
 view.append(button('Cancel current transfer',()=>{if(busy){transferCanceled=true;if(currentJob)request('data/cancel',currentJob).catch(()=>{})}}),node('p','Browse ordinary folders from the card root. Private system directories, credentials and sensitive card data remain protected. USB storage is exclusive; safely eject before returning to Panel.', 'muted'));
 if(!st.accepting||st.busy||st.approval){view.append(button('Refresh status',render));return}
 let recoveryBox=node('section',undefined,'card');view.append(recoveryBox);
 recoveryBox.append(node('h3','Upload recovery'),button('Check interrupted upload',()=>work(async()=>{await render()},false)));
 try{
    let s=await job('upload/recovery-status','/');
    if(s.exists){
       recoveryBox.append(node('p',s.active?'Upload currently active':s.valid?'Interrupted upload: '+s.target:'Invalid upload checkpoint','danger'));
       if(s.valid)recoveryBox.append(node('p',fmtBytes(s.bytes)+' / '+fmtBytes(s.total)+(s.resumable?' — select the original file to resume':' — recovery data is incomplete')));
       if(!s.active&&s.resumable){
           const pick=node('input'),meter=node('progress');
           meter.max=s.total||1;meter.value=s.bytes;pick.type='file';pick.hidden=true;
           pick.onchange=()=>{const source=pick.files[0];pick.value='';if(!source)return;
               work(async()=>{if(source.size!==s.total)throw Error('Select the original file with the same size');
                   await uploadFile(source,s.target,false,true)})};
           recoveryBox.append(meter,node('p',Math.floor(100*s.bytes/(s.total||1))+'% saved · choose the original file to verify it'),pick,button('Resume upload',()=>pick.click()))
       }
       if(!s.active)recoveryBox.append(button('Discard interrupted upload',()=>{if(confirm('Discard only the staged upload and recovery metadata? Existing destination files will not be deleted.'))work(()=>job('upload/recovery-clear','/',s.generation,s.valid?'DISCARD '+s.target:'DISCARD INVALID CHECKPOINT'))}));
    }else recoveryBox.append(node('p','No interrupted upload.'));
 }catch(e){recoveryBox.append(node('p','Recovery status unavailable: '+e.message,'danger'))}
 let data;try{data=await job('browse',folder,filePage)}catch(e){view.append(node('p',e.message),button('Return to root',()=>{folder='/';filePage=0;render()}));return}
 let crumbs=node('div');let go=p=>{folder=p;filePage=0;render()};crumbs.append(button('SD root',()=>go('/')));let path='';for(let part of folder.split('/').filter(Boolean)){path+='/'+part;let target=path;crumbs.append(button(part,()=>go(target)))}view.append(node('h3','Files · '+folder),crumbs,button('Up',()=>go(parent(folder))),button('Refresh folder',render));
 let file=node('input');file.type='file';file.multiple=true;let replace=node('input');replace.type='checkbox';let overwriteLabel=node('label','Allow overwrite (confirmation required)');overwriteLabel.prepend(replace);
 view.append(button('Transfer diagnostics',()=>work(showTransferDiagnostics,false)),file,overwriteLabel,button('Upload selected files',()=>work(async()=>{if(!file.files.length)throw Error('Select files');if(replace.checked&&!confirm('Overwrite existing files with the selected uploads?'))throw Error('Cancelled');let queue=Array.from(file.files),dest=folder,allow=replace.checked;for(let i=0;i<queue.length;i++){let f=queue[i];msg.textContent='File '+(i+1)+' of '+queue.length+': '+f.name;await uploadFile(f,joined(dest,f.name),allow)}})));
 if(folder.toLowerCase()!=='/backups'){
    view.append(button('New folder',()=>{let n=prompt('Folder name');if(n)work(()=>job('mkdir',joined(folder,n)))}),button('New empty file',()=>{let n=prompt('File name');if(n)work(()=>job('create',joined(folder,n)))}));
 }
 if(sdClipboard){let c=sdClipboard;view.append(node('p',(c.copy?'Copy: ':'Move: ')+c.path),button('Paste here',()=>{let dest=joined(folder,c.path.split('/').pop());if(confirm((c.copy?'Copy ':'Move ')+c.path+' to '+dest+'?'))work(async()=>{await job(c.copy?'copy':'move',c.path,dest);sdClipboard=null})}),button('Clear selection',()=>{sdClipboard=null;render()}))}
 let query=node('input');query.placeholder='Filter current page';view.append(query);
 table(['Name','Size','Action'],data.entries.map(e=>{let path=joined(folder,e.name),box=node('div');if(e.protected)return[e.name,'Protected',node('span','Use its watch tool / USB locally','muted')];
    if(e.directory)box.append(button('Open',()=>{folder=path;filePage=0;render()}));
    else{box.append(button('Download',()=>work(()=>downloadFile(path,e.size),false)));if(e.writable&&e.size<=32768&&!path.toLowerCase().startsWith('/backups/'))box.append(button('Edit text',()=>work(()=>editTextFile(path,e.size),false)))}
    if(e.writable){
      box.append(button('Rename',()=>{let n=prompt('New name',e.name);if(n&&n!==e.name)work(()=>job('move',path,joined(folder,n)))}),button('Move',()=>{sdClipboard={path,copy:false,generation:st.generation};render()}));
      box.append(button('Copy',()=>{sdClipboard={path,copy:true,generation:st.generation};render()}));
      box.append(button(e.directory?'Delete empty folder':'Delete',()=>{if(confirm('Permanently delete '+path+(e.directory?' (empty folder only)':'')+'?'))work(()=>job('delete',path))}));
      if(e.directory)box.append(button('Delete tree',()=>{if(prompt('Delete folder and all contents: '+path+'? Type ERASE to confirm.')==='ERASE')work(()=>job('delete/tree',path,'ERASE'))}));
    }
    return[e.name,e.directory?'Folder':fmtBytes(e.size),box]
 }));
 let rows=view.querySelectorAll('tr');query.oninput=()=>{for(let r of Array.from(rows).slice(1))r.hidden=!r.textContent.toLowerCase().includes(query.value.toLowerCase())};
 if(filePage)view.append(button('Previous',()=>{filePage--;render()}));if(data.more)view.append(button('Next',()=>{filePage++;render()}))
}
function cardEditor(c={}){view.replaceChildren(node('h2',c.id?'Edit card':'New card'));let name=input('Name',c.name||''),category=input('Category',c.category||'Membership'),number=input('ID number',c.number||''),barcode=longInput('Barcode value',c.barcode||''),types=['NONE','QR_CODE','CODE_128','CODE_39','CODE_93','EAN_13','EAN_8','UPC_A','UPC_E','ITF','CODABAR','DATA_MATRIX','PDF_417','AZTEC'],type=select(types.map(x=>[x,x]),c.type||'NONE',()=>{});if(c.type&&!types.includes(c.type)){let o=node('option',c.type);o.value=c.type;type.append(o);type.value=c.type}row('Barcode format',type);let note=longInput('Note',c.note||''),expiry=input('Expiry',c.expiry||''),encoding=input('Encoding',c.encoding||'UTF-8'),color=input('Color','#'+(c.color??0x155c82).toString(16).padStart(6,'0'),'color'),fav=node('input'),sens=node('input');fav.type=sens.type='checkbox';fav.checked=!!c.favorite;sens.checked=!!c.sensitive;let preview=node('div',undefined,'metric'),title=node('strong',name.value||'Card'),num=node('p',number.value||'ID number');preview.append(title,num);function updatePreview(){preview.style.background=color.value;title.textContent=name.value||'Card';num.textContent=number.value||'ID number'};name.oninput=number.oninput=color.oninput=updatePreview;updatePreview();view.append(preview);row('Favorite',fav);row('Sensitive (watch PIN required after save)',sens);view.append(button('Save',()=>work(async()=>{if(c.sensitive)await approve('card',c.id);await job('card/save',c.id||'',name.value,category.value,number.value,barcode.value,type.value,note.value,expiry.value,encoding.value,parseInt(color.value.slice(1),16),fav.checked?1:0,sens.checked?1:0)})),button('Cancel',render));if(c.sensitive)setTimeout(()=>{if(name.isConnected&&!busy){for(let field of [name,category,number,barcode,note,expiry,encoding])field.value='';msg.textContent='Authorized card edit expired';render()}},120000)}
// NFC library access is intentionally user initiated; no idle refresh or RF commands.
let nfcDeadline=0;
async function nfcApprove(){await approve('nfc','profiles');nfcDeadline=Date.now()+115000}
function nfcLanding(){
    nfcDeadline=0;
    view.replaceChildren(node('h2','Saved Tags'),node('p','Unlock Vault on the watch and approve library access with your watch PIN. Access expires after two minutes. Protected profiles require a Panel key grant.','muted'),
        button('Authorize and browse',()=>work(async()=>{await nfcApprove();await nfcBrowse()},false)));
}
function nfcEnd(){return work(async()=>{await request('data/nfc/revoke','');nfcLanding()},false)}
async function nfcBrowse(group='Default',page=0,filter='',groupPage=0){
    const groups=await job('nfc/groups',groupPage), profiles=await job('nfc/list',group,page,filter);
    if(!nfcDeadline||Date.now()>=nfcDeadline||tab!=='Saved Tags'||!token)return;
    view.replaceChildren(node('h2','Saved Tags'),button('Authorize again',()=>work(async()=>{await nfcApprove();await nfcBrowse(group,page,filter,groupPage)},false)),button('End access',nfcEnd));
    let g=input('Group',group);g.maxLength=24;
    let f=input('Name filter',filter);f.maxLength=24;
    view.append(button('Browse',()=>work(()=>nfcBrowse(g.value,0,f.value,groupPage),false)));
    let groupRow=node('div');for(let name of groups.names)groupRow.append(button(name,()=>work(()=>nfcBrowse(name),false)));
    if(groupPage)groupRow.append(button('Previous groups',()=>work(()=>nfcBrowse(group,page,filter,groupPage-1),false)));
    if(groups.more)groupRow.append(button('Next groups',()=>work(()=>nfcBrowse(group,page,filter,groupPage+1),false)));
    view.append(groupRow,button('New profile',()=>nfcEditor(g.value)),button('Import from browser',()=>nfcFile(g.value)),
        button('Import from watch SD',()=>nfcSdImport(g.value,false)),button('Restore watch SD export',()=>nfcSdImport(g.value,true)));
    table(['Profile','Actions'],profiles.names.map(name=>{let actions=node('div');
        actions.append(button('Edit',()=>work(async()=>nfcEditor(group,await job('nfc/read',group,name),true),false)),
            button('Export',()=>{let format=prompt('Export format: ndef or nfc','ndef');if(format==='ndef'||format==='nfc')work(async()=>{await job('nfc/export',group,name,format);alert('Export saved on watch SD; existing files are not overwritten')},false)}),
            button('Delete',()=>{if(confirm('Delete '+name+'?'))work(async()=>{await job('nfc/delete',group,name);await nfcBrowse(group,0,filter)},false)}));return [name,actions]}));
    if(page)view.append(button('Previous',()=>work(()=>nfcBrowse(group,page-1,filter,groupPage),false)));
    if(profiles.more)view.append(button('Next',()=>work(()=>nfcBrowse(group,page+1,filter,groupPage),false)));
}
function nfcEditor(group,p={},replace=false){
    if(!nfcDeadline||Date.now()>=nfcDeadline||tab!=='Saved Tags'||!token)return;
    view.replaceChildren(node('h2',replace?'Edit profile':'New profile'));
    let g=input('Group',group),name=input('Name',p.name||''),kind=select([['text','Text'],['uri','URI']],p.kind||'text',()=>{});
    g.maxLength=name.maxLength=24;g.readOnly=name.readOnly=replace;row('Type',kind);
    let content=longInput('NDEF content',p.content||'');content.maxLength=220;
    view.append(button('Save',()=>{if(replace&&!confirm('Replace saved profile?'))return;work(async()=>{await job('nfc/save',g.value,name.value,kind.value,content.value,replace?'1':'0');content.value='';await nfcBrowse(g.value)},false)}),
        button('Cancel',()=>{content.value='';work(()=>nfcBrowse(group),false)}),button('End access',()=>{content.value='';nfcEnd()}));
}
function nfcSdImport(group,restore){
    let file=prompt('File name in /nfc/'+(restore?'exports':'imports')+' (name.ndef or name.nfc)','');
    if(!file)return;let m=/^(.+)\.(ndef|nfc)$/i.exec(file);if(!m){msg.textContent='Choose a .ndef or .nfc file';return}
    work(async()=>nfcEditor(group,await job('nfc/import',m[1],m[2].toLowerCase(),restore?'1':'0')),false);
}
function nfcFile(group){
    let f=node('input');f.type='file';f.accept='.ndef,.nfc';
    f.onchange=()=>{let file=f.files[0];if(!file)return;let m=/^(.+)\.(ndef|nfc)$/i.exec(file.name);
        if(!m||file.size===0||file.size>512){msg.textContent='Choose a plaintext .ndef or .nfc file (max 512 bytes)';return}
        work(async()=>{let bytes=new Uint8Array(await file.arrayBuffer());try{let hex=Array.from(bytes,x=>x.toString(16).padStart(2,'0')).join('');nfcEditor(group,await job('nfc/import-bytes',m[1],m[2].toLowerCase(),hex))}finally{bytes.fill(0);f.value=''}},false)};
    f.click();
}
async function cardsView(){let storage=await api('status');view.append(node('p',(storage.idwallet_storage||'')+(storage.idwallet_sync_age_s<4294967295?' · Last sync '+storage.idwallet_sync_age_s+'s ago':'')),button('Sync to SD',()=>action('idwallet/sync','')));let data=await job('cards',cardPage);view.append(node('p','Sensitive cards require a fresh watch PIN for each view or save. Sensitive deletion is local only. Catima imports from a CSV in /Panel; imports are non-sensitive unless marked later.','muted'),button('Add card',()=>cardEditor()),button('Import Catima CSV',()=>{let p=prompt('Path to CSV in /Panel','/Panel/catima.csv');if(p&&confirm('Import these cards as non-sensitive?'))work(async()=>{let r=await job('card/import',p);alert('Added '+r.added+', skipped '+r.skipped)})}));table(['Card','Sensitive','Action'],data.entries.map(e=>{let b=node('div');if(e.sensitive)b.append(button('Edit (watch PIN)',()=>work(async()=>{await approve('card',e.id);cardEditor(await job('card/read',e.id))},false)));else b.append(button('Edit',()=>work(async()=>cardEditor(await job('card/read',e.id)),false)),button('Delete',()=>{if(confirm('Delete '+e.name+'?'))work(()=>job('card/delete',e.id))}));return[e.name,e.sensitive?'Yes':'No',b]}));view.append(button('Previous',()=>{cardPage=Math.max(0,cardPage-1);render()}),button('Next',()=>{if(data.more){cardPage++;render()}}))}
async function vaultView(data){view.append(node('p',(data.vault_storage||'')+(data.vault_sync_age_s<4294967295?' · Last sync '+data.vault_sync_age_s+'s ago':'')),button('Sync to SD',()=>action('vault/sync','')));view.append(node('p',data.vault_configured?['Locked','Permitted Lock','Unlocked'][data.vault_state]:'Not configured'),node('p','Unlock on the watch. Reveal an individual record only after entering the physical watch PIN. Encryption keys and secure file contents remain local.','muted'),button('Lock Vault',()=>{if(confirm('Lock Vault?'))action('vault/lock','')}));if(data.vault_state!==2)return;let entries=await job('vault/list',vaultPage);view.append(button('Add record',()=>{view.replaceChildren(node('h2','New Vault record'));let kind=select([['0','Note'],['1','Credential'],['2','WiFi'],['3','API'],['4','Code'],['5','Custom'],['7','Generated key']],1,()=>{});row('Kind',kind);let title=input('Title'),user=input('Username'),secret=input('Secret','','password'),ref=input('Structured reference'),detail=input('Detail / HTTPS origin for API header');view.append(button('Save',()=>work(async()=>{let value=secret.value;secret.value='';await job('vault/add',kind.value,title.value,user.value,value,ref.value,detail.value)})),button('Cancel',render))}));
table(['Title','Kind','Reference','Action'],entries.map(e=>{let b=node('div');if(e.kind!=='Secure File'&&e.kind!=='Encryption Key')b.append(button('Reveal (watch PIN)',()=>work(async()=>{await approve('vault',e.id);let r=await job('vault/read',e.id);view.replaceChildren(node('h2','Authorized record'));let secret=node('pre',[r.title,r.user,r.secret,r.detail].join('\n'));view.append(secret,button('Hide',render));setTimeout(()=>{secret.textContent='';},30000)},false)),button('Edit record (watch PIN)',()=>work(async()=>{await approve('vault',e.id);let r=await job('vault/read',e.id);view.replaceChildren(node('h2','Authorized edit'));let title=input('Title',r.title),user=input('Username',r.user),secret=input('Secret',r.secret,'password'),detail=longInput('Detail',r.detail);view.append(button('Save (watch PIN)',()=>work(async()=>{await approve('vault',e.id);await job('vault/update',e.id,title.value,user.value,secret.value,detail.value);secret.value=''})),button('Cancel',render));setTimeout(()=>{if(secret.isConnected&&!busy){secret.value=title.value=user.value=detail.value='';msg.textContent='Authorized edit expired';render()}},120000)},false)));b.append(button('Grants',()=>work(async()=>{let grants=await job('vault/get-grants',e.id);view.replaceChildren(node('h2','Tool grants: '+e.title));let tools=await api('tools'),choices=[...new Set([...tools.map(t=>t.reference),...(e.kind==='API Secret'?['SDK HTTPS','Add-on Manager']:[]),...grants])],picked=new Set(grants);view.append(node('p','Select up to four exact tool grants. Existing special grants are preserved unless unchecked.','muted'));for(let ref of choices){let c=node('input');c.type='checkbox';c.checked=picked.has(ref);c.onchange=()=>{if(c.checked&&picked.size>=4){c.checked=false;return}if(c.checked)picked.add(ref);else picked.delete(ref)};row(ref,c)}view.append(button('Save grants',()=>{if(confirm('Replace all grants?'))work(async()=>{await approve('vault',e.id);await job('vault/grants',e.id,...picked)})}),button('Cancel',render))},false)),button('Delete',()=>{if(confirm('Permanently remove '+e.title+' from Vault?'))work(async()=>{await approve('vault',e.id);await job('vault/delete',e.id)})}));return[e.title,e.kind,e.reference,b]}));view.append(button('Previous',()=>{vaultPage=Math.max(0,vaultPage-1);render()}),button('Next',()=>{if(entries.length===8&&vaultPage<2){vaultPage++;render()}}))}

function timeToolsView(data){
 let g=node('div',undefined,'grid');g.append(metric('Countdown',['Idle','Running','Paused','Expired'][data.timer_state]+' · '+Math.ceil(data.timer_remaining_ms/1000)+' s'),metric('Stopwatch',(data.stopwatch_elapsed_ms/1000).toFixed(2)+' s · '+data.stopwatch_laps+' laps'));view.append(g,node('p','These controls use the same timer, alarm and stopwatch as the watch. Refresh reads current state on demand.','muted'),button('Refresh',render));
 if(data.alarm_available){view.append(node('h3','Daily alarm'));let h=input('Hour (24-hour)',data.alarm_hour,'number'),m=input('Minute',data.alarm_minute,'number'),e=node('input');h.min=0;h.max=23;m.min=0;m.max=59;e.type='checkbox';e.checked=data.alarm_enabled;row('Enabled',e);view.append(button('Save alarm',()=>action('alarm',[h.value,m.value,e.checked?1:0].join('\n'))));let vib=select([[1,'On'],[0,'Off']],data.alarm_vibrate?1:0,()=>{}),audio=select([[1,'On'],[0,'Off']],data.alarm_audio?1:0,()=>{}),volume=input('Alarm volume %',data.alarm_volume,'number'),snooze=select([[5,'5 min'],[10,'10 min'],[20,'20 min']],data.alarm_snooze,()=>{});volume.min=0;volume.max=100;row('Alarm vibration',vib);row('Alarm sound',audio);row('Snooze',snooze);view.append(button('Save alerts',()=>action('alarm/alerts',[vib.value,audio.value,volume.value,snooze.value].join('\n'))));if(data.alarm_ringing)view.append(button('Dismiss',()=>action('alarm/dismiss','')),button('Snooze',()=>action('alarm/snooze','')))}else view.append(node('p','Alarm disabled in Tools','muted'));
 if(data.timer_available){view.append(node('h3','Countdown timer'));let n=input('Duration (seconds)',Math.max(1,Math.round(data.timer_total_ms/1000)),'number');n.min=1;n.max=86399;if(data.timer_state===0)view.append(button('Start',()=>action('timer/start',n.value)));if(data.timer_state===1)view.append(button('Pause',()=>action('timer/pause','')));if(data.timer_state===2)view.append(button('Resume',()=>action('timer/resume','')));view.append(button(data.timer_state===3?'Dismiss':'Reset',()=>action('timer/reset','')))}
 if(data.stopwatch_available){view.append(node('h3','Stopwatch'),button(data.stopwatch_running?'Pause':'Start',()=>action('stopwatch/'+(data.stopwatch_running?'pause':'start'),'')));if(data.stopwatch_running&&data.stopwatch_laps<50)view.append(button('Lap',()=>action('stopwatch/lap','')));view.append(button('Reset',()=>action('stopwatch/reset','')))}
 if(data.calendar_available){view.append(node('h3','Calendar'));let body=node('div'),month=new Date(data.year,data.month-1,1);function draw(){body.replaceChildren(node('strong',month.toLocaleDateString(undefined,{month:'long',year:'numeric'})));let g=node('div');g.style.cssText='display:grid;grid-template-columns:repeat(7,1fr);gap:4px;text-align:center;max-width:460px;margin:10px 0';for(let d of ['Sun','Mon','Tue','Wed','Thu','Fri','Sat'])g.append(node('span',d,'muted'));for(let i=0;i<month.getDay();i++)g.append(node('span',''));for(let d=1;d<=new Date(month.getFullYear(),month.getMonth()+1,0).getDate();d++){let cell=node('span',String(d));cell.style.padding='7px';if(month.getFullYear()===data.year&&month.getMonth()+1===data.month&&d===data.day)cell.style.cssText+=';background:#12483e;border-radius:6px;color:var(--accent)';g.append(cell)}body.append(g)}view.append(button('Previous month',()=>{month.setMonth(month.getMonth()-1);draw()}),button('Today',()=>{month=new Date(data.year,data.month-1,1);draw()}),button('Next month',()=>{month.setMonth(month.getMonth()+1);draw()}),body);draw()}
}
function locationShareView(){
 if(viewOnly)return;
 const note=node('p','Centre Maps for up to one minute while watch GPS acquires. Online maps may request tiles for this area.','muted');
 const result=node('p',''),session=token,page=seq;
 let attempt=0;
 const current=id=>id===attempt && session===token && page===seq && !document.hidden && !viewOnly;
 const send=async(id,body)=>{
   if(!current(id))return;
   if(body!=='clear' && queued){result.textContent='Panel busy. Share again after the current request.';return}
   try{await api('gps/hint',body);if(current(id))result.textContent=body==='clear'?'Location cleared.':'Shared once with the watch.'}
   catch{if(current(id))result.textContent='Sharing unavailable. Check watch lock and GPS mode.'}
 };
 view.append(note,button('Share location once',()=>{
   const id=++attempt;
   if(!window.isSecureContext || !navigator.geolocation){result.textContent='Location requires a secure connection and device support.';return}
   result.textContent='Getting location...';
   const fail=()=>{if(current(id))result.textContent='No recent location within 100 m accuracy. Check location permission.'};
   navigator.geolocation.getCurrentPosition(p=>{
     if(!current(id))return;
     const {latitude,longitude,accuracy}=p.coords,age=Math.ceil(Date.now()-p.timestamp);
     if(![latitude,longitude,accuracy,age].every(Number.isFinite)||Math.abs(latitude)>90||Math.abs(longitude)>180||accuracy<=0||accuracy>100||age<0||age>10000)return fail();
     send(id,[Math.round((latitude+90)*1e6),Math.round((longitude+180)*1e6),Math.ceil(accuracy),age].join('\n'));
   },fail,{maximumAge:5000,timeout:10000,enableHighAccuracy:true});
 }),button('Clear shared location',()=>send(++attempt,'clear')),result);
}
function gpsStatusView(data){let g=node('div',undefined,'grid');g.append(metric('GPS radio',data.powered?'On':'Off'),metric('Fix',data.fix?'Available':'No fix'),metric('Satellites',data.satellites),metric('Fix age',data.fix_age_ms<0?'—':Math.round(data.fix_age_ms/1000)+' s'));view.append(g,node('p','GPS owners: '+(data.owners.join(', ')||'None')),node('p','Manual GPS control changes only the manual lease. Other tools retain their GPS leases. Precise location is not exposed.','muted'),button(data.manual?'Release manual GPS':'Start manual GPS',()=>action('gps/manual',data.manual?'0':'1')),button('Refresh',render));locationShareView()}
// Date & Time: the display is extrapolated from the watch, never the phone's
// timezone. Poll only while a sync is active; preserve unsaved form inputs.
let dateTimeLive=null;
function timeView(data){
 const sourceNames=['RTC only','Manual','GPS (offline)','NTP (Wi-Fi)'],zones=['Fixed UTC offset','America/New_York','America/Chicago','America/Denver','America/Los_Angeles','America/Anchorage','Pacific/Honolulu','Europe/London','Central Europe','Asia/Kolkata','Asia/Tokyo','GPS estimate'];
 const clock=node('strong'),utc=node('span'),last=node('span'),state=node('span');
 const summary=node('div');summary.className='metric';summary.append(node('span','Watch local time','muted'),clock,utc);view.append(summary);
 const statusRow=node('p');statusRow.append(node('strong','Status: '),state);const lastRow=node('p');lastRow.append(node('strong','Last sync: '),last);view.append(statusRow,lastRow);
 const source=select(sourceNames.map((x,i)=>[i,x]),data.source,changed);
 const interval=select(['Manual only','On connection / GPS fix','Hourly','Daily'].map((x,i)=>[i,x]),data.interval,changed);
 const zone=select(zones.map((x,i)=>[i,x]),data.zone,changed);
 row('Time source',source);
 const intervalRow=row('Sync interval',interval),hint=node('p','','section-note');view.append(hint);
 const primary=input('Primary NTP server',data.primary),secondary=input('Secondary NTP server (optional)',data.secondary);
 primary.maxLength=secondary.maxLength=95;
 const ntpHint=node('p','Use a LAN hostname or IP for local-only synchronization.','section-note');view.append(ntpHint);
 row('Timezone',zone);
 const offsetText=m=>{let a=Math.abs(m);return 'UTC'+(m<0?'-':'+')+String(Math.floor(a/60)).padStart(2,'0')+':'+String(a%60).padStart(2,'0')};
 let offsets=[];for(let m=-720;m<=840;m+=15)offsets.push([m,offsetText(m)]);
 const offset=select(offsets,data.offset,changed),offsetRow=row('UTC offset',offset),dst=node('input');dst.type='checkbox';dst.checked=data.dst;dst.onchange=changed;
 const dstRow=row('Regional daylight saving',dst),zoneHint=node('p','','section-note');view.append(zoneHint);
 const manual=input('Local date and time',data.clock_local||'','datetime-local');manual.step=1;manual.min='2020-01-01T00:00';manual.max='2060-12-31T23:59:59';
 const manualButton=button('Set local time',()=>{let t=manual.value;if(t.length===16)t+=':00';if(!t||!manual.checkValidity()){msg.textContent='Enter valid local date and time';return}if(confirm('Set the watch clock?'))work(()=>api('time/manual',t+'\n'+payload()))});
 const saveButton=button('Save settings',()=>action('time',payload()));
 const syncButton=button('Sync now',()=>work(async()=>{await api('time',payload());await api('time/sync','')}));
 const refreshButton=button('Refresh status',()=>work(async()=>{const next=await api('time');if(dateTimeLive===live)update(next)},false));
 view.append(manualButton,saveButton,syncButton,refreshButton);
 let dirty=false;
 function dstSupported(){let z=Number(zone.value);return (z>=1&&z<=5)||z===7||z===8}
 function payload(){let src=Number(source.value);return [source.value,src>=2?interval.value:data.interval,zone.value,Number(zone.value)===0?offset.value:data.offset,dstSupported()?(dst.checked?1:0):(data.dst?1:0),src===3?primary.value.trim():data.primary,src===3?secondary.value.trim():data.secondary].join('\n')}
 function visibility(){
   let src=Number(source.value),z=Number(zone.value);
   intervalRow.hidden=hint.hidden=src<2;
   primary.parentElement.hidden=secondary.parentElement.hidden=ntpHint.hidden=src!==3;
   offsetRow.hidden=z!==0;dstRow.hidden=!dstSupported();
   manual.parentElement.hidden=manualButton.hidden=src!==1;syncButton.hidden=src<2;
   hint.textContent=src===2?'Automatic sync reuses GPS fixes. Sync now waits up to 5 min.':'Requires connected WiFi. Sync now uses the configured NTP servers.';
   zoneHint.textContent=z===11?'GPS estimates longitude only; select a region for exact DST.':'Regional DST rules apply only to supported regions.';
   syncButton.disabled=!!live.running&&!dirty;
 }
 function changed(){dirty=true;visibility()}
 primary.oninput=secondary.oninput=changed;
 const duration=s=>s<60?s+' sec ago':s<3600?Math.floor(s/60)+' min ago':s<86400?Math.floor(s/3600)+' hr ago':Math.floor(s/86400)+' d ago';
 const live={stamp:seq,received:0,clockMs:NaN,running:false,pollAt:0,polling:false,update,tick};
 dateTimeLive=live;
 function update(next){
   live.received=performance.now();live.pollAt=live.received;live.clockMs=next.clock_local?Date.parse(next.clock_local+'Z'):NaN;
   live.running=!!next.running;live.info=next;utc.textContent=next.clock_local?' '+offsetText(Number(next.utc_offset)):'';
   state.textContent=next.status||'—';syncButton.disabled=live.running&&!dirty;tick();
 }
 function tick(){
   syncButton.disabled=live.running&&!dirty;
   let elapsed=Math.max(0,Math.floor((performance.now()-live.received)/1000)),info=live.info;
   clock.textContent=Number.isFinite(live.clockMs)?new Date(live.clockMs+elapsed*1000).toISOString().slice(0,19).replace('T',' '):'Clock unavailable';
   last.textContent=info.last_sync_valid?(sourceNames[info.last_sync_source]||'Unknown')+' · '+duration(Math.max(0,info.last_sync_age_s)+elapsed)+' · '+info.last_sync_utc:'None this boot';
   if(info.gps_elapsed_s>=0&&live.running){let total=info.gps_timeout_s||300,n=Math.min(total,info.gps_elapsed_s+elapsed);state.textContent='GPS seeking '+Math.floor(n/60)+':'+String(n%60).padStart(2,'0')+' / '+Math.floor(total/60)+':'+String(total%60).padStart(2,'0')}
 }
 update(data);visibility();
}
setInterval(async()=>{
 const live=dateTimeLive;if($('idle-prompt').open||!live||tab!=='Date & Time'||live.stamp!==seq||!token||document.hidden)return;
 live.tick();
 if(!live.running||live.polling||busy||rendering||performance.now()-live.pollAt<2500)return;
 live.polling=true;live.pollAt=performance.now();
 try{let next=await api('time');if(dateTimeLive===live&&live.stamp===seq&&tab==='Date & Time')live.update(next)}
 catch(e){if(dateTimeLive===live&&live.stamp===seq){msg.textContent=e.message;live.running=false;live.tick()}}
 finally{live.polling=false}
},1000);
async function addonWork(path,value){await work(async()=>{let r=await request('addon/'+path,value);if(r.code===202){for(let i=0;i<300;i++){let a=await api('addons');if(!a.busy){msg.textContent=a.status;if(a.status!=='OK'&&a.status!=='Ok'&&a.status!=='Ready')alert(a.status);return}await new Promise(resolve=>setTimeout(resolve,500))}throw Error('Add-on operation still running')}})}
function addonsView(data){if(!data.available){view.append(node('p','Add-on SDK not included in this firmware.'));return}view.append(node('p',data.busy?'Working…':data.status),node('p',data.trusted?'Publisher: '+data.fingerprint:'Trust the publisher on the watch before installing packages.','muted'),button('Load',()=>addonWork('load','')),button('Refresh catalog',()=>addonWork('refresh','')),button('Install from HTTPS URL',()=>{let url=prompt('Signed package URL');if(url)addonWork('direct',url)}),button('Install SD package',()=>{let name=prompt('Signed .twp filename in /Addons');if(name)addonWork('sd',name)}));let src=input('Catalog URL',data.source);view.append(button('Save source',()=>addonWork('source',src.value)));table(['Installed','Version','Action'],data.installed.map(p=>{let b=node('div');b.append(button('Tools',()=>work(async()=>{let rows=await api('addon/details',p.id);view.replaceChildren(node('h2',p.name||p.id));table(['Tool','Enabled','Auto-start','Grants','Action'],rows.map(c=>{let e=node('input'),a=node('input');e.type=a.type='checkbox';e.checked=c.enabled;a.checked=c.auto_start;e.onchange=()=>addonWork('enable',[p.id,c.id,e.checked?1:0].join('\n'));a.onchange=()=>addonWork('autostart',[p.id,c.id,a.checked?1:0].join('\n'));return[c.id,e,a,c.grants,button('Stop',()=>addonWork('stop',[p.id,c.id,0].join('\n')))]}));view.append(button('Back',render))},false)),button('Remove',()=>{if(confirm('Remove '+p.id+'?'))addonWork('remove',p.id)}));if(p.rollback)b.append(button('Rollback',()=>{if(confirm('Rollback '+p.id+'?'))addonWork('rollback',p.id)}));return[p.name||p.id,p.version,b]}));table(['Catalog package','Version','Action'],data.catalog.map(p=>[p.name||p.id,p.version,button('Install / update',()=>addonWork('install',p.id))]))}
function profileEditor(p){view.replaceChildren(node('h2','API profile '+(p.slot+1)),node('p','Use Vault API records for secret headers: Username = exact header name; Detail = exact HTTPS origin (scheme, host and optional port); grant API Tools for permitted lock. Never put secrets in the URL or body.','muted'));let name=input('Name',p.name||''),url=input('URL',p.url||'https://'),method=select(['GET','POST','PUT','PATCH','DELETE'].map((x,i)=>[i,x]),p.method||0,()=>{});row('Method',method);let body=longInput('JSON body (non-secret)',p.body||''),interval=input('Run every N minutes (0=manual, 5–1440)',p.interval||0,'number'),h1=input('Header 1 name',p.header1||''),r1=input('Header 1 Vault reference',p.ref1||''),h2=input('Header 2 name',p.header2||''),r2=input('Header 2 Vault reference',p.ref2||'');view.append(button('Save',()=>{if(Number(interval.value)>0&&!confirm('Enable periodic requests while the watch is unlocked?'))return;action('profile/save',[p.slot,name.value,method.value,url.value,body.value,interval.value,h1.value,r1.value,h2.value,r2.value].map(x=>encodeURIComponent(String(x))).join('\n'))}),button('Cancel',render))}
function profilesView(data){view.append(node('p','Manual or interval API calls, with verified HTTPS or local numeric-IP HTTP. AP mode can configure profiles, but cannot execute client requests. The watch only retains HTTP status and response byte count.','muted'),node('p',data.status+' · HTTP '+data.http+' · '+data.bytes+' bytes'),button('Refresh',render),button('Stop current',()=>action('profile/stop','')));if(data.history?.length){view.append(node('h3','Recent executions · RAM only'));table(['Profile','Result','HTTP','Bytes','Duration'],data.history.map(h=>[h.slot+1,h.status,h.http,h.bytes,h.duration_ms+' ms']))}table(['Profile','Schedule','Action'],data.profiles.map(p=>{let b=node('div');b.append(button(p.exists?(p.readable?'Edit':'Unavailable'):'Add',()=>p.exists?work(async()=>profileEditor(await api('profile/details',String(p.slot))),false):profileEditor(p)));if(p.exists){b.append(button('Run',()=>action('profile/run',String(p.slot))),button('Remove',()=>{if(confirm('Remove '+p.name+'?'))action('profile/remove',String(p.slot))}))}return[p.exists?(p.name||'Recovery required'):'Empty slot '+(p.slot+1),p.exists?(p.interval?p.interval+' min':'Manual'):'—',b]}))}

function metric(label,value){let m=node('div',undefined,'metric');m.append(node('span',label,'muted'),node('strong',String(value)));return m}
function wifiView(data){
    view.append(node('p',data.ap?'Direct AP · network switching and scans are unavailable in this mode.':'LAN · current WiFi connection is preserved while Panel runs.','muted'));
    for(let [k,v] of Object.entries({Connection:data.connected?'Connected':'Not connected',SSID:data.ssid||'—',RSSI:data.rssi===undefined?'—':data.rssi+' dBm',IP:data.ip||data.address,Gateway:data.gateway||'—',Mask:data.mask||'—'}))valueRow(k,v);

    view.append(button('Refresh',render));let scan=button('Discover nearby networks',()=>action('wifi/scan',''));scan.disabled=data.ap||data.scan===1;view.append(scan,node('p',['Idle','Scanning… refresh in a few seconds','Complete','Cancelled','Failed'][data.scan]||'Unknown'));
    let ssid=input('SSID'),password=input('Password','','password');let save=button('Save network to Vault',()=>{if(confirm('Save or replace the Vault credential for '+ssid.value+'?'))work(async()=>{let pw=password.value;password.value='';await job('wifi/save',ssid.value,pw)})});save.disabled=!data.vault_unlocked;view.append(save,node('p','Unlock Vault on the watch before provisioning. The current WiFi link is not changed. Connect to a different network locally after stopping Panel.','muted'));
    if(data.legacy){let migrate=button('Migrate legacy WiFi credential',()=>{if(confirm('Move the existing plaintext WiFi credential into Vault and remove its legacy copy?'))work(()=>job('wifi/migrate'))});migrate.disabled=!data.vault_unlocked;view.append(migrate)}
    table(['SSID','Signal','Channel','Security',''],data.networks.map(n=>[n.ssid||'(hidden)',n.rssi+' dBm',n.channel,n.open?'Open':'Protected',button('Use',()=>{ssid.value=n.ssid;password.focus()})]));
}
function meshView(data){
    view.append(node('p','Sharing remains opt-in on the physical watch. You can revoke it here without broadcasting anything.','muted'));
    table(['Sharing','State','Control'],[['identity','Identity'],['telemetry','Telemetry'],['position','GPS position']].map(([key,label])=>{let b=button('Disable',()=>action('mesh/disable',key));b.disabled=!data[key];return[label,data[key]?'Enabled':'Disabled',b]}));
}
function saveDownload(name,text){let url=URL.createObjectURL(new Blob([text],{type:'text/plain'})),a=node('a');a.href=url;a.download=name;a.click();setTimeout(()=>URL.revokeObjectURL(url),1000)}
function layoutView(raw,tools,status,defaults){
    const values=new Map(),keyOf=line=>line.replace(/^\uFEFF/,'').match(/^\s*([^#=]+?)\s*=/)?.[1].trim();
    for(let line of (defaults+"\n"+raw).split(/\r?\n/)){let k=keyOf(line);if(k)values.set(k,line.slice(line.indexOf('=')+1).split('#')[0].trim())}
    const split=k=>(values.get(k)||'').split(',').map(s=>s.trim()).filter(Boolean);
    const root=tools.filter(t=>!t.parent&&!t.shortcut_only).map(t=>t.reference),order=[...new Set([...split('tools.order'),...root])],hidden=new Set(split('tools.hide')),fav=[...new Set(split('shortcuts.tools').map(ref=>ref==='Time'?'Time Tools':ref==='Task Mgr'?'Task Manager':ref.startsWith('feature:')&&tools.some(t=>t.reference==='tool:'+ref.slice(8))?'tool:'+ref.slice(8):ref))],control=split('quick.controls'),actions=split('quick.actions');
    const targets=['none','time','meshtastic','tools','quick_controls','settings','gps','lora','wifi_radio','bluetooth','nfc','calendar','stopwatch','timer','alarm','diagnostics','task_manager','shortcuts'];
    const human=x=>x.replaceAll('_',' ').replace(/^./,c=>c.toUpperCase());
    const area=node('div',undefined,'layout-editor');view.append(area);
    area.append(node('p','Active layout: '+status.source+(status.flash_ready?'':' • Internal flash unavailable')+(status.invalid_internal?' • Invalid internal profile':'')+'. Changes are staged until applied.','muted'));
    const fields={},stacks={};
    const primary=(name,fn)=>{let b=button(name,fn);b.className='layout-primary';return b};
    const actionsRow=(...items)=>{let d=node('div',undefined,'layout-actions');d.append(...items);area.append(d);return d};
    function item(label,el){let d=node('div',undefined,'layout-field'),l=node('label',label);if(!el.id)el.id='field-'+(++fieldId);l.htmlFor=el.id;d.append(l,el);area.append(d)}
    function arrows(line,list,i,redraw){for(let d of [-1,1]){let b=button(d<0?'↑':'↓',()=>{let j=i+d;[list[i],list[j]]=[list[j],list[i]];redraw()});b.disabled=i<0||i+d<0||i+d>=list.length;b.title=d<0?'Move up':'Move down';line.append(b)}}
    area.append(node('h3','Home navigation'));
    area.append(node('p','Choose screens in order for each stack. An empty stack disables that action. Power advances, Back reverses, and horizontal edge swipes follow the stack direction. Shortcuts expands to all favorite pages using the selected grid size. An add-on, if selected, is a standalone destination.','muted'));
    for(let key of ['swipe_left','swipe_right','swipe_up','swipe_down','back','power']){
        let k='home.'+key;
        if(!['swipe_left','swipe_right','power'].includes(key)){
            let value=values.get(k)||'none',opts=[...new Set([...targets,value])],el=select(opts.map(x=>[x,human(x)]),value,()=>{});
            fields[k]=el;item(human(key),el);continue;
        }
        let sk=k+'.stack',details=node('details',undefined,'layout-stack'),summary=node('summary',human(key)),box=node('div'),list=split(sk);
        const addonTargets=tools.filter(t=>!t.parent&&t.reference.startsWith('addon:')).map(t=>t.reference);
        const choices=[...targets.filter(x=>x!=='none'),...addonTargets];
        details.append(summary,box);area.append(details);stacks[sk]=list;
        function redraw(){
            const name=x=>({wifi_radio:'WiFi',gps:'GPS',lora:'LoRa',nfc:'NFC'}[x]||tools.find(t=>t.reference===x)?.name||human(x));
            const chain=list.map(name).join(' → ');
            summary.textContent=human(key)+' · '+(chain||'Disabled');
            box.replaceChildren();
            for(let target of [...list,...choices.filter(x=>!list.includes(x))]){
                let i=list.indexOf(target),line=node('div',undefined,'layout-item'),c=node('input'),l=node('label');
                c.type='checkbox';c.checked=i>=0;c.disabled=i<0&&(list.length>=16||(target.startsWith('addon:')?list.length>0:list.some(x=>x.startsWith('addon:'))));
                c.onchange=()=>{if(c.checked)list.push(target);else list.splice(i,1);redraw()};
                l.append(c,document.createTextNode((i>=0?(i+1)+'. ':'')+name(target)));line.append(l);if(i>=0)arrows(line,list,i,redraw);box.append(line);
            }
        }
        redraw();
    }
    function listEditor(title,list,hide,afterChange=()=>{}){
        area.append(node('h3',title));let box=node('div'),drag=null;
        function redraw(){box.replaceChildren();list.forEach((name,i)=>{
            let line=node('div',undefined,'layout-item');line.draggable=true;
            line.ondragstart=e=>{drag=i;e.dataTransfer.setData('text/plain',String(i))};line.ondragover=e=>e.preventDefault();line.ondrop=e=>{e.preventDefault();if(drag!==null){list.splice(i,0,list.splice(drag,1)[0]);drag=null;redraw()}};line.ondragend=()=>drag=null;
            let l=node('label');if(hide){let c=node('input');c.type='checkbox';c.checked=!hidden.has(name);c.title='Visible';c.onchange=()=>c.checked?hidden.delete(name):hidden.add(name);l.append(c)}l.append(document.createTextNode(name));line.append(l);arrows(line,list,i,redraw);
            if(!hide)line.append(button('Remove',()=>{list.splice(i,1);redraw()}));box.append(line);
        });afterChange()}
        area.append(box);redraw();return redraw;
    }
    listEditor('Tools order and visibility',order,true);
    let pick=select([],'',()=>{}),addFavorite=button('Add shortcut',()=>{if(pick.value&&!fav.includes(pick.value)){fav.push(pick.value);redrawFav()}});
    function refreshFavoriteChoices(){
        const current=pick.value,remaining=tools.filter(t=>!fav.includes(t.reference));
        pick.replaceChildren();
        for(let t of remaining){let o=node('option',t.parent?t.parent+' / '+t.name:t.name);o.value=t.reference;pick.append(o)}
        if(!remaining.length){let o=node('option','All available tools added');o.value='';pick.append(o)}
        pick.value=remaining.some(t=>t.reference===current)?current:remaining[0]?.reference||'';
        pick.disabled=addFavorite.disabled=!remaining.length;
    }
    let grid=select([['2x2','2 x 2 (4 per page)'],['3x2','3 x 2 (6 per page)'],['3x3','3 x 3 (9 per page)'],['4x3','4 x 3 (12 per page)'],['4x4','4 x 4 (16 per page)']],values.get('shortcuts.grid')||'4x4',()=>{});
    fields['shortcuts.grid']=grid;item('Shortcut grid (rows × columns)',grid);
    let redrawFav=listEditor('Favorite shortcuts',fav,false,refreshFavoriteChoices);
    actionsRow(pick,addFavorite);
    let redrawActions=listEditor('Quick actions',actions,false),ap=select(['settings','lock'].map(x=>[x,human(x)]),'settings',()=>{});
    actionsRow(ap,button('Add action',()=>{if(!actions.includes(ap.value)){actions.push(ap.value);redrawActions()}}));
    let redrawControls=listEditor('Quick controls',control,false),cp=select(['wifi','bluetooth','gps','lora','nfc','brightness'].map(x=>[x,human(x)]),'wifi',()=>{});
    actionsRow(cp,button('Add control',()=>{if(!control.includes(cp.value)){control.push(cp.value);redrawControls()}}));
    function generated(){
        let updates={'tools.order':order.join(', '),'tools.hide':[...hidden].join(', '),'shortcuts.tools':fav.join(', '),'quick.controls':control.join(', '),'quick.actions':actions.join(', ')};
        for(let [k,v] of Object.entries(fields))updates[k]=v.value;
        for(let [k,v] of Object.entries(stacks))updates[k]=v.join(', ');
        for(let k of ['home.swipe_left','home.swipe_right','home.power','available-home-targets','available-screens'])updates[k]=null;
        let lines=[];for(let line of raw.split(/\r?\n/)){let k=keyOf(line);if(k&&Object.hasOwn(updates,k)){let v=updates[k];delete updates[k];if(v!==null){let hash=line.indexOf('#');lines.push(k+' = '+v+(hash>=0?' '+line.slice(hash):''))}}else lines.push(line)}
        for(let [k,v] of Object.entries(updates))if(v!==null)lines.push(k+' = '+v);return lines.join('\n');
    }
    // Preserve an invalid draft so it can be corrected rather than losing edits.
    async function applyLayout(path,body){
        if(busy)return;busy=true;
        try{await api(path,body);msg.textContent='Layout applied'}catch(e){msg.textContent=e.message;return}finally{busy=false}
        await render();
    }
    actionsRow(primary('Apply layout',()=>{if(confirm('Apply the layout to the watch?'))applyLayout('layout',generated())}));
    actionsRow(primary('Download layout',()=>saveDownload('layout.txt',generated())));
    let details=node('details'),summary=node('summary','Advanced text editor'),editor=node('textarea');editor.value=raw;editor.maxLength=8192;
    details.append(summary,editor,button('Load visual draft into editor',()=>editor.value=generated()),primary('Validate and save text',()=>{if(confirm('Apply this text layout?'))applyLayout('layout',editor.value)}));area.append(details);
    area.append(node('h3','SD layouts'),node('p','Import a profile from /Layouts or export the active/default profile to the watch SD card. Exports do not include unapplied edits.','muted'));
    let sd=select([], '',()=>{}),imp=primary('Import & apply',()=>{if(sd.value&&confirm('Import and apply '+sd.value+'? Unapplied edits will be discarded.'))applyLayout('layout/sd/import',sd.value)});imp.disabled=true;
    async function refreshSd(){let files=await api('layout/sd');sd.replaceChildren();for(let f of files){let o=node('option',f);o.value=f;sd.append(o)}imp.disabled=!files.length}
    actionsRow(sd,button('List / refresh SD',()=>work(refreshSd,false)),imp);
    actionsRow(button('Export current to SD',()=>{if(confirm('Export active layout to /Layouts/layout.txt?'))work(async()=>{await api('layout/sd/export','current');await refreshSd()},false)}),button('Export default to SD',()=>{if(confirm('Export factory layout to /Layouts/layout_default.txt?'))work(async()=>{await api('layout/sd/export','default');await refreshSd()},false)}));
    area.append(node('h3','Layout source URL'),node('p','The watch downloads and validates the file over its Wi-Fi connection. HTTPS is recommended. Download to SD leaves the active layout unchanged.','muted'));
    let url=node('input');url.type='url';url.value=status.url;url.maxLength=512;url.placeholder='https://example.com/layout.txt';item('Source URL',url);
    let remoteStatus=node('p',status.message,'muted');area.append(remoteStatus);
    async function download(mode){
        if(busy)return;busy=true;let applied=false;
        try{
            await api('layout/url',url.value.trim());await api('layout/download',mode);
            for(let i=0;i<90;i++){
                await new Promise(r=>setTimeout(r,1000));let st=await api('layout/status');remoteStatus.textContent=st.message;
                if(!st.busy){if(!st.success)throw Error(st.message);msg.textContent=st.message;applied=mode==='apply';return}
            }
            throw Error('Download still running; check status again.');
        }catch(e){msg.textContent=e.message}finally{busy=false;if(applied)await render()}
    }
    actionsRow(button('Save source URL',()=>work(()=>api('layout/url',url.value.trim()),false)),button('Check status',()=>work(async()=>{let st=await api('layout/status');remoteStatus.textContent=st.message},false)));
    actionsRow(button('Download to SD',()=>{if(confirm('Download and replace /Layouts/layout.txt?'))download('sd')}),primary('Download & apply',()=>{if(confirm('Download and apply layout? Unapplied edits will be discarded.'))download('apply')}));
}
// One in-flight capture, one canvas, no device-side encoder or stream.
let share=null,refreshInterval=0,quality=2,closingShare=Promise.resolve();
function closeShare(){
    let state=share;if(!state)return;
    share=null;clearTimeout(state.timer);state.image=null;state.canvas.width=0;state.canvas.height=0;
    if(token){let key=token;let stop=()=>panelFetch('screen/stop','',key).catch(()=>{});closingShare=Promise.resolve(state.pending).catch(()=>{}).then(stop)}
}
// Decode directly to the browser's reusable RGBA image. Reject malformed
// lengths or packets before displaying/accepting input from a frame.
function decodeScreen(data,w,h,stride,encoding,rgba){
    let src=new Uint8Array(data),count=w*h,out=0;
    function color(lo,hi){let v=lo|(hi<<8);rgba[out++]=((v>>11)&31)*255/31;rgba[out++]=((v>>5)&63)*255/63;rgba[out++]=(v&31)*255/31;rgba[out++]=255}
    if(encoding==='raw'){
        if(stride<w*2||stride*h!==src.length)throw Error('Invalid raw frame');
        for(let y=0;y<h;y++)for(let x=0;x<w;x++){let i=y*stride+x*2;color(src[i],src[i+1])}
    }else if(encoding==='rle565'){
        if(stride!==w*2||!src.length||src.length>=count*2)throw Error('Invalid compressed frame');
        for(let i=0;i<src.length;){
            let tag=src[i++],n=(tag&127)+1;
            if(out+n*4>rgba.length)throw Error('Invalid compressed frame');
            if(tag&128){if(i+2>src.length)throw Error('Truncated frame');let lo=src[i++],hi=src[i++];for(let j=0;j<n;j++)color(lo,hi)}
            else{if(i+n*2>src.length)throw Error('Truncated frame');for(let j=0;j<n;j++)color(src[i++],src[i++])}
        }
        if(out!==rgba.length)throw Error('Incomplete compressed frame');
    }else throw Error('Unknown frame encoding');
}
function screenView(){
    closeShare();
    view.append(node('p','Half resolution is recommended. Tap or swipe on the preview; Power and Back are on the left, Home below. Protected screens and the sleeping display cannot be shared. Refresh does not prevent auto-lock. Use full resolution for ordinary IDWallet barcodes.','muted'));
    let canvas=node('canvas'),status=node('p','Not sharing','muted'),controls=node('div'),stage=node('div',undefined,'watch-stage'),side=node('div',undefined,'watch-side'),id=0,origin=null;controls.id='screen-controls';status.setAttribute('role','status');canvas.setAttribute('aria-label','Watch screen preview');
    canvas.width=410;canvas.height=502;
    let state={canvas,timer:0,pending:null,active:false,image:null},retryCount=0;
    const live=()=>share===state&&state.active&&tab==='Screen Share'&&!!token;
    const clear=()=>{id=0;origin=null;canvas.getContext('2d').clearRect(0,0,canvas.width,canvas.height)};
    const schedule=(delay=refreshInterval)=>{clearTimeout(state.timer);if(live()&&delay&&!document.hidden)state.timer=setTimeout(capture,delay)};
    async function run(fn){if(!live()||state.pending)return false;let p=fn();state.pending=p;try{await p;return true}catch(e){if(live()){clear();status.textContent=e.message}return false}finally{state.pending=null}}
    async function capture(){
        if(!live()||state.pending||document.hidden||origin)return;
        clearTimeout(state.timer);
        let next=refreshInterval;
        const ok=await run(async()=>{
            let begun=performance.now(),resolution=quality;
            status.textContent='Capturing…';
            // Half resolution negotiates lossless packing; the watch falls
            // back to raw when compression does not save enough bandwidth.
            let path=resolution===2?'screen/frame/2/'+id+'/rle':'screen/frame'+(id?'/1/'+id:'');
            let r=await panelFetch(path,undefined,token,20000);
            if(!live())return;
            if(r.status===409||r.status===429){
                if(r.status===409){id=0;origin=null}
                status.textContent='Watch busy · waiting for refresh';
                next=++retryCount<=2?(r.status===429?900:400):refreshInterval?Math.max(2000,refreshInterval):0;
                return;
            }
            retryCount=0;
            if(!r.ok){
                if(r.status===401){logout();return}if(r.status===423){showPaused();return}
                let reason=proxyError(r)||await r.text();
                try{reason=JSON.parse(reason).message||reason}catch(_){}
                // Protected/locked screens never stay visible or get polled.
                if(r.status===403){next=0;if(reason==='Start sharing first'){clear();status.textContent=reason;state.active=false;return}}
                else next=refreshInterval?Math.max(5000,refreshInterval):0;
                throw Error(reason);
            }
            if(r.status===204){status.textContent='Unchanged · '+Math.round(performance.now()-begun)+' ms';return}
            let parts=(r.headers.get('X-Panel-Frame')||'').split(' '),[frame,w,h,stride,captureMs]=parts.slice(0,5).map(Number),encoding=parts[5]||'raw',data=await r.arrayBuffer();
            if(!live())return;
            if(resolution!==quality){id=0;next=100;return}
            if(!frame||w!==Math.ceil(410/resolution)||h!==Math.ceil(502/resolution)||!Number.isInteger(stride)||stride<w*2)throw Error('Invalid frame');
            if(canvas.width!==w||canvas.height!==h){canvas.width=w;canvas.height=h;state.image=null}
            let ctx=canvas.getContext('2d');if(!state.image)state.image=ctx.createImageData(w,h);
            decodeScreen(data,w,h,stride,encoding,state.image.data);
            ctx.putImageData(state.image,0,0);id=frame;
            // Cap snapshot CPU duty cycle when the watch is rendering slowly.
            if(next&&Number.isFinite(captureMs))next=Math.max(next,Math.min(5000,Math.ceil(captureMs*3)));
            status.textContent=w+'×'+h+' · '+(data.byteLength/1024).toFixed(1)+' KiB'+(encoding==='rle565'?' packed':'')+' · capture '+captureMs+' ms · total '+Math.round(performance.now()-begun)+' ms';
        });if(!ok&&next)next=Math.max(5000,next);schedule(next);
    }
    async function sendInput(command){
        if(viewOnly||!live()||!id||state.pending)return;
        clearTimeout(state.timer);let frame=id;id=0;retryCount=0;
        status.textContent='Sending input…';
        await run(async()=>{await api('screen/input',frame+' '+command);if(live())status.textContent='Input accepted'});
        // One fresh frame after the accepted input; the firmware still
        // refuses capture while the touch gesture is in progress.
        schedule(command.startsWith('s ')?350:160);
    }
    function point(e){let r=canvas.getBoundingClientRect();return [Math.max(0,Math.min(409,Math.floor((e.clientX-r.left)*410/r.width))),Math.max(0,Math.min(501,Math.floor((e.clientY-r.top)*502/r.height)))]}
    canvas.onpointerdown=e=>{if(viewOnly||!live()||!id||state.pending||!e.isPrimary)return;clearTimeout(state.timer);origin=point(e);canvas.setPointerCapture(e.pointerId)};
    canvas.onpointerup=e=>{if(!origin||!e.isPrimary)return;let a=origin,b=point(e);origin=null;if(Math.hypot(a[0]-b[0],a[1]-b[1])<20){b=a;sendInput('t '+a.join(' ')+' '+b.join(' '))}else sendInput('s '+a.join(' ')+' '+b.join(' '))};
    canvas.onpointercancel=()=>{origin=null;schedule()};
    let start=button('Start sharing',async()=>{if(state.active||state.pending||!token)return;state.active=true;share=state;canvas.width=410;canvas.height=502;state.image=null;id=0;retryCount=0;await closingShare;if(!live())return;let started=false;await run(async()=>{await api('screen/start','');started=true;status.textContent='Sharing started'});if(!started){state.active=false;return}await capture()});
    let stop=button('Stop sharing',()=>{closeShare();state.active=false;status.textContent='Stopped';canvas.width=410;canvas.height=502});
    let refresh=button('Refresh',()=>{retryCount=0;capture()});
    let rate=select([[0,'Manual'],[1000,'1 second'],[2000,'2 seconds'],[5000,'5 seconds'],[10000,'10 seconds']],refreshInterval,v=>{refreshInterval=Number(v);if(live())schedule()});
    let power=button('Power',async()=>{if(id){await sendInput('p');return}if(!live()||state.pending)return;await run(()=>api('screen/wake',''));schedule(350)}),back=button('Back',()=>sendInput('b')),home=button('Home',()=>sendInput('h'));
    power.setAttribute('aria-label','Power (short press)');home.className='watch-home';side.append(power,back);stage.append(side,canvas,home);
    let leave=button('Leave Panel setup',async()=>{if(!live()||state.pending)return;await run(()=>api('screen/leave-setup',''));schedule(250)});
    if(viewOnly)for(let b of [power,back,home,leave])b.disabled=true;
    controls.append(start,stop,refresh,leave);
    view.append(controls,status,stage);
    row('Auto refresh',rate);
    row('Resolution',select([[1,'Full'],[2,'Half']],quality,v=>{quality=Number(v);id=0;retryCount=0;if(live()){if(!state.pending)capture();else schedule(250)}}));
}
document.addEventListener('visibilitychange',()=>{if(document.hidden&&share){closeShare();if(tab==='Screen Share'&&token)render()}});
window.addEventListener('pagehide',()=>{if(share&&token)fetch('/api/screen/stop',{method:'POST',headers:{'X-Panel-Token':token,'Content-Type':'text/plain'},body:'',keepalive:true}).catch(()=>{})});
async function api(path,body){return (await request(path,body)).value}
async function action(path,value){if(busy)return;busy=true;try{await api(path,value);msg.textContent='Updated';}catch(e){msg.textContent=e.message}finally{busy=false}await render()}
function logout(){resetSessionControls();$('upload-progress').hidden=true;transferCanceled=true;taskSortMode='running';taskShowInactive=false;toolsDraft=null;toolsSortMode='default';toolsSearch='';dateTimeLive=null;setMenu(false,false);$('menu-toggle').hidden=true;closeShare();rerender=false;sdClipboard=null;folder='/';filePage=0;token='';seq++;$('token').value='';$('password').value='';$('app').hidden=true;$('login').hidden=false;$('stop').hidden=true;$('connection').textContent='Not connected';view.replaceChildren();expiry=0;viewOnly=false;sessionInfo=null;backupPage=0}
async function signIn(pair=''){
    const b=$('connect');
    if(b.disabled||token)return;
    b.disabled=true;
    try{
    let body;
    if(pair){
        if(!/^[0-9a-f]{64}$/.test(pair))throw Error('Invalid login QR. Scan a new code on the watch.');
        body=pair;msg.textContent='Signing in with the watch QR…';
    }else{
    let username=$('username').value,password=$('password').value,code=$('token').value.trim();
    if(!username||!password||!/^[0-9]{6}$/.test(code)||/[\r\n]/.test(username+password))throw Error('Enter username, password and six-digit code');
    body=[username,password,code].join('\n')
    }
    let controller=new AbortController(),timer=setTimeout(()=>controller.abort(),15000),r,key;
    try{r=await fetch(pair?'/api/pair':'/api/login',{method:'POST',headers:{'Content-Type':'text/plain'},body,cache:'no-store',redirect:'error',signal:controller.signal});key=await r.text()}catch(e){throw Error(e.name==='AbortError'?'Login timed out. Check the watch and proxy.':'Cannot reach Panel. Check the watch and HTTPS connection.')}finally{clearTimeout(timer)}let upstream=proxyError(r);if(upstream)throw Object.assign(Error(upstream),{httpStatus:r.status,transport:true});
    if(!r.ok)throw Error(key);if(!/^[0-9a-f]{32}$/.test(key))throw Error('Invalid session response');token=key;
    let data=await api('status');sessionInfo=data;viewOnly=!!data.view_only;syncSession(data.session_ms);tab='Dashboard';
    for(let b of $('tabs').querySelectorAll('button'))b.hidden=viewOnly&&!allowedViewOnly.has(b.dataset.tab);
    for(let d of $('tabs').querySelectorAll('details'))d.hidden=!Array.from(d.querySelectorAll('button')).some(b=>!b.hidden);
    $('token').value='';$('login').hidden=true;$('app').hidden=false;$('menu-toggle').hidden=false;$('stop').hidden=false;msg.textContent='';render()
}catch(e){logout();msg.textContent=e.message}finally{$('password').value='';b.disabled=false}}
$('connect').onclick=()=>signIn();
function scanLogin(){
    if(!location.hash.startsWith('#pair='))return;
    const ticket=location.hash.slice(6);
    try{history.replaceState(null,'',location.pathname)}
    catch(e){msg.textContent='Cannot clear the login link. Use manual sign-in.';return}
    if(location.protocol!=='https:'||!ticket){msg.textContent='Invalid QR link. Scan again on HTTPS.';return}
    return signIn(ticket)
}
$('stop').onclick=async()=>{if(confirm('Stop the web server and release its Wi-Fi lease?')){try{await api('stop','')}catch(e){}logout();msg.textContent='Panel stopped or disconnected'}};
const groups={'Overview':['Dashboard','Screen Share'],'Configure & Control':['Settings','Date & Time','Tools Manager','Layout Manager','Add-on Manager','Task Manager','SD Manager'],'View':['Memory Details','Diagnostics','Network Activity Log'],'Radio':['WiFi','GPS','Bluetooth','LoRa','NFC'],'Tools':['Recent Tools','Time Tools','Scanner','Analyze','Wardriver','WiFi Audit','BLE Audit','BLE Spoof','Mouse','Meshtastic','SX1262 Sub-GHz Radio','Pager','API Tools','ESP-NOW','Mic Rec','Assist','Vault','IDWallet','Saved Tags','Panel','Installed add-on tools']};
const allowedViewOnly=new Set(['Dashboard','Screen Share','Memory Details','Diagnostics','Network Activity Log']);
const direct={'Layout Manager':'Layout Manager','Task Manager':'Task Manager','Diagnostics':'Diagnostics','Memory Details':'Memory Details','SD Manager':'SD Manager','Date & Time':'Date & Time','Time Tools':'Time Tools','WiFi':'WiFi','Vault':'Vault','IDWallet':'IDWallet','API Tools':'API Tools','Meshtastic':'Meshtastic','GPS':'GPS','tool:gps/status':'GPS','tool:time/alarm':'Time Tools','tool:time/timer':'Time Tools','tool:time/stopwatch':'Time Tools','tool:time/calendar':'Time Tools','tool:wifi-audit/network-activity':'Network Activity Log','LoRa Radio':'LoRa','Bluetooth':'Bluetooth','NFC':'NFC'};
const restricted=new Set(['Panel','NFC','tool:nfc/reader','tool:nfc/mifare','tool:nfc/emulator','tool:nfc/saved','tool:nfc/writer','tool:nfc/memory','tool:nfc/diagnostics','tool:api/dongle','BLE Spoof','tool:ble-spoof/tests','tool:ble-spoof/rid','Mouse','tool:wifi-audit/evil-twin','tool:wifi-audit/pwn','tool:wifi-audit/deauth','tool:wifi-audit/arp-mitm','tool:wifi-audit/wpa3-sae']);
function navigate(name){if(busy)return;if(name!=='Settings')showPowerDetails=false;if(tab==='Tools Manager'&&toolsDraft?.pending()&&!confirm('Discard unapplied tool changes?'))return;if(name!=='Date & Time')dateTimeLive=null;if(tab!==name){if(tab==='Saved Tags'){nfcDeadline=0;request('data/nfc/revoke','').catch(()=>{})}closeShare();seq++;tab=name}setMenu(false);if(mobileMenu.matches)window.scrollTo(0,0);render()}
for(let [heading,items] of Object.entries(groups)){
 let group=node('details');group.open=true;group.append(node('summary',heading));
 for(let name of items){let b=button(name,()=>navigate(name));b.dataset.tab=name;group.append(b)}$('tabs').append(group)
}
const mobileMenu=matchMedia('(max-width:820px)');
function setMenu(open,restore=true){open=!!open&&mobileMenu.matches&&!$('app').hidden;$('drawer').classList.toggle('expanded',open);$('menu-backdrop').hidden=!open;document.body.classList.toggle('menu-open',open);$('menu-toggle').setAttribute('aria-expanded',String(open));if(open)$('menu-close').focus();else if(restore&&mobileMenu.matches&&!$('menu-toggle').hidden)$('menu-toggle').focus()}
$('menu-toggle').onclick=()=>setMenu(!$('drawer').classList.contains('expanded'));
$('menu-close').onclick=$('menu-backdrop').onclick=()=>setMenu(false);
mobileMenu.addEventListener('change',()=>setMenu(false,false));
document.addEventListener('keydown',e=>{if(!$('drawer').classList.contains('expanded'))return;if(e.key==='Escape'){e.preventDefault();setMenu(false)}else if(e.key==='Tab'){let focusable=[...$('drawer').querySelectorAll('button,summary')].filter(x=>!x.disabled&&x.getClientRects().length);if(!focusable.length)return;let first=focusable[0],last=focusable[focusable.length-1];if(e.shiftKey&&document.activeElement===first){e.preventDefault();last.focus()}else if(!e.shiftKey&&document.activeElement===last){e.preventDefault();first.focus()}}});
function highlight(name){$('menu-toggle').textContent='☰ '+name;for(let b of $('tabs').querySelectorAll('button')){let active=b.dataset.tab===name;b.classList.toggle('active',active);if(active){b.setAttribute('aria-current','page');b.closest('details').open=true}else b.removeAttribute('aria-current')}}
let sessionWarned=false,extending=false,checkingSession=false;
function showPaused(){
    if(!token)return;
    if(tab==='Saved Tags')nfcLanding();
    $('session-prompt').close();
    if(!$('idle-prompt').open){closeShare();$('idle-prompt').showModal()}
}
async function checkSession(){
    if(!token||checkingSession)return;
    checkingSession=true;
    const key=token;
    try{
        const s=await api('session/check');
        if(key!==token)return;
        if(!s.session_ms){logout();return}
        if(!s.idle_ms){showPaused();$('idle-error').textContent='Waiting for watch resume'}
        else if($('idle-prompt').open){
            $('idle-prompt').close();$('idle-error').textContent='';msg.textContent='Panel resumed'
        }
        syncSession(s.session_ms)
    }catch(e){
        if(token===key){
            if(Date.now()>=expiry)logout();
            else $('idle-error').textContent=e.message
        }
    }finally{checkingSession=false}
}
$('idle-prompt').oncancel=e=>e.preventDefault();
$('check-session').onclick=checkSession;
$('leave-session').onclick=()=>logout();
function resetSessionControls(){
    $('idle-prompt').close();$('idle-error').textContent='';$('session-prompt').close();$('extend').hidden=true;
    $('extend').disabled=$('session-confirm').disabled=false;
    $('session-error').textContent='';sessionWarned=extending=false
}
function syncSession(ms){
    expiry=Date.now()+ms;
    if(ms>300000){sessionWarned=false;$('session-prompt').close()}
    $('extend').hidden=false;
    sessionTick()
}
function sessionTick(){
    if(tab==='Saved Tags'&&nfcDeadline&&Date.now()>=nfcDeadline)nfcLanding();
    if(!token||!expiry)return;
    const left=Math.max(0,expiry-Date.now()),seconds=Math.ceil(left/1000);
    const label=Math.floor(seconds/60)+'m '+seconds%60+'s';
    $('connection').textContent=(viewOnly?'View only':'Management')+' · '+label+' remaining';
    $('session-left').textContent=label;
    if(!left){if(!extending)checkSession();return}
    if($('idle-prompt').open){$('idle-time').textContent=label+' remaining';return}
    if(left<=300000&&!sessionWarned&&!extending){
        sessionWarned=true;
        $('session-error').textContent='';
        $('session-prompt').showModal()
    }
}
async function extendSession(){
    if(!token||extending)return;
    const key=token;
    extending=$('extend').disabled=$('session-confirm').disabled=true;
    $('session-error').textContent='';
    try{
        const answer=await api('session/extend','');
        if(token!==key)return;
        if(!Number.isFinite(answer.session_ms)||answer.session_ms<=0)throw Error('Session time unavailable');
        syncSession(answer.session_ms);
        msg.textContent='Session extended by 30 minutes'
    }catch(e){
        if(token===key)($('session-prompt').open?$('session-error'):msg).textContent=e.message
    }finally{
        if(token===key){extending=$('extend').disabled=$('session-confirm').disabled=false;sessionTick()}
    }
}
$('extend').onclick=$('session-confirm').onclick=extendSession;
$('session-later').onclick=()=>$('session-prompt').close();
setInterval(sessionTick,1000);
// Detect idle pause and watch-side extensions without keeping idle sessions alive.
setInterval(()=>{if(token&&!document.hidden&&(!busy||uploadPauseRequested)&&!rendering&&!extending&&!$('idle-prompt').open)checkSession()},30000);

function radioView(name,status){
 let i=(status.radios||[]).findIndex(r=>r.name===name||(name==='LoRa'&&r.name==='LoRa'));if(i<0){view.append(node('p','Radio status unavailable','muted'));return}
 let r=status.radios[i];
 let mode=select([['On','On'],['Auto','On-Demand'],['Off','Off']],r.mode==='On-Demand'?'Auto':r.mode,v=>action('radio',i+'='+v));if(name==='WiFi')mode.options[2].disabled=true;row('Radio mode',mode);
 valueRow('Radio status',(r.powered?'ON':'OFF')+(r.pending?' · switching':''));
 valueRow('Power state',r.power_state);
 if(name==='WiFi'){row('Internet Access',select([[0,'Off'],[1,'On']],status.internet?1:0,v=>action('internet',v)));view.append(node('p','To turn WiFi off, stop Panel and use the watch.','muted'))}
 if(name==='LoRa')view.append(button('Meshtastic',()=>navigate('Meshtastic')));
 if(name==='Bluetooth'||name==='LoRa')view.append(button('Open Screen Share',()=>navigate('Screen Share')));
}
function recentToolsView(data){
    view.append(node('p','Tool openings on this watch since boot. Background operations do not count.','muted'),button('Refresh',render));
    function section(title,items){
        view.append(node('h3',title));if(!items.length){view.append(node('p','No tools yet.','muted'));return}
        table(['Tool','Opens','Action'],items.map(t=>{
            const ref=t.reference,dest=direct[ref]||direct[t.parent]||(ref.startsWith('addon:')?'Installed add-on tools':t.parent||ref);
            const canOpen=Object.values(groups).flat().includes(dest)&&!restricted.has(ref);
            return[t.parent?t.parent+' / '+t.name:t.name,t.count,canOpen?button('Open',()=>navigate(dest)):'Watch only'];
        }));
    }
    section('Last opened',data.recent);section('Most opened',data.frequent);
}
function toolLinks(name,catalog,childrenOnly=false){
 const root=catalog.find(t=>t.reference===name&&!t.parent),children=catalog.filter(t=>t.parent===name);
 if(!childrenOnly&&root){valueRow('Tool status',root.effective?'Enabled':'Disabled');if(!children.length){view.append(node('p',restricted.has(root.reference)?'This tool requires local watch operation.':'Use the watch interface through Screen Share for features without a dedicated Panel form.','section-note'));if(!restricted.has(root.reference)&&root.effective)view.append(button('Open Screen Share',()=>navigate('Screen Share')))}}
 if(children.length){view.append(node('h3','Tools'));table(['Tool','Status','Action'],children.map(t=>{let dest=direct[t.reference];return[t.name,t.effective?'Enabled':'Disabled',restricted.has(t.reference)?'Local only':dest&&dest!==name?button('Open',()=>navigate(dest)):t.effective?button('Screen Share',()=>navigate('Screen Share')):'Disabled']}))}
 if(name==='WiFi Audit'&&!children.some(t=>t.reference==='tool:wifi-audit/network-activity'))view.append(button('Network Activity Log',()=>navigate('Network Activity Log')));
 if(!root&&!children.length&&!childrenOnly)view.append(node('p','Tool unavailable in this firmware.','muted'));
}
function installedToolsView(data){
 if(!data.available){view.append(node('p','Add-on SDK not included in this firmware.'));return}
 view.append(button('Add-on Manager',()=>navigate('Add-on Manager')),node('p','Select an installed package to manage its individual tools.','muted'));
 if(!data.installed.length)view.append(node('p','No installed add-ons.','muted'));
 for(let p of data.installed)view.append(button(p.name||p.id,()=>work(async()=>{
    let rows=await api('addon/details',p.id);view.replaceChildren(node('h2',p.name||p.id),button('← Installed add-on tools',()=>navigate('Installed add-on tools')));
    table(['Tool','Enabled','Auto-start','Action'],rows.map(c=>{let e=node('input'),a=node('input');e.type=a.type='checkbox';e.checked=c.enabled;a.checked=c.auto_start;e.onchange=()=>addonWork('enable',[p.id,c.id,e.checked?1:0].join('\n'));a.onchange=()=>addonWork('autostart',[p.id,c.id,a.checked?1:0].join('\n'));let b=node('div');b.append(button('Stop',()=>addonWork('stop',[p.id,c.id,0].join('\n'))),button('Screen Share',()=>navigate('Screen Share')));return[c.id,e,a,b]}));
 },false)));
}
// Tools Manager edits are a browser-local draft until one atomic Apply.
let toolsDraft=null,toolsSortMode='default',toolsSearch='';
let taskSortMode='running',taskShowInactive=false;
function taskManagerView(data){
    const controls=node('div',undefined,'task-actions'),summary=node('p',undefined,'muted'),results=node('div');
    const stopAll=button('Stop all',()=>{if(confirm('Stop every active task, including Panel and WiFi? This will disconnect the current session.'))stop('task/stop-all','',true)});
    const radioOff=button('Radio off',()=>{if(confirm('Stop active tasks and set WiFi, Bluetooth, GPS, LoRa and NFC to Off? Panel will disconnect.'))stop('task/radio-off','',true)});
    const stopOthers=button('Stop other tasks',()=>{if(confirm('Stop active tasks other than WiFi and Panel?'))stop('task/stop-others','',false)});
    const refresh=button('Refresh',()=>render());
    controls.append(stopAll,radioOff,stopOthers,refresh);view.append(controls);
    view.append(node('p','WiFi and Panel can be stopped remotely, but doing so disconnects this session. Radio off also changes radio policy to Off.','muted'));
    let filter=node('label'),check=node('input');check.type='checkbox';check.checked=taskShowInactive;
    filter.append(check,document.createTextNode(' Show inactive inventory'));
    const order=select([['running','Running first'],['inactive','Inactive first']],taskSortMode,v=>{taskSortMode=v;draw()});
    let filters=node('div',undefined,'task-actions');filters.append(filter,order);view.append(summary,filters,results);
    check.onchange=()=>{taskShowInactive=check.checked;draw()};
    async function stop(path,body,disconnect){
        if(busy)return;busy=true;
        try{
            let r=await api(path,body);
            if(disconnect){logout();msg.textContent=r.message||'Stop requested; Panel disconnected';return}
            msg.textContent=r.message||'Stop requested';
        }catch(e){msg.textContent=e.message;return}finally{busy=false}
        await render();
    }
    function draw(){
        let count=data.filter(t=>t.running).length;
        summary.textContent=count+' active '+(count===1?'task':'tasks')+(taskShowInactive?' · '+(data.length-count)+' inactive subsystems':'');
        stopOthers.disabled=!data.some(t=>t.running&&!t.disconnects);stopAll.disabled=!count;
        results.replaceChildren();
        let visible=data.filter(t=>t.running||taskShowInactive).sort((a,b)=>taskSortMode==='running'?Number(b.running)-Number(a.running):Number(a.running)-Number(b.running));
        if(!visible.length){results.append(node('p','No active tasks.','muted'));return}
        let t=table(['Task','State','Action'],visible.map(t=>{
            let b=button('Stop',()=>{if(confirm('Stop '+t.name+'?'+(t.disconnects?' Panel will disconnect.':'')))stop('task/stop',String(t.id),t.disconnects)});
            b.disabled=!t.running;
            return[t.name,node('span',t.running?'Running':'Inactive',t.running?'task-running':'muted'),b];
        }),results);
        let th=t.querySelector('thead th:nth-child(2)');
        th.setAttribute('aria-sort',taskSortMode==='running'?'descending':'ascending');
        th.replaceChildren(button('State '+(taskSortMode==='running'?'↓':'↑'),()=>{taskSortMode=taskSortMode==='running'?'inactive':'running';order.value=taskSortMode;draw()}));
    }
    draw();
}
function toolsManagerView(data){
 const draft=new Map(),locked=t=>t.protected||t.reference==='Panel'||t.reference==='WiFi';
 const query=node('input');query.value=toolsSearch;query.placeholder='Search tools or folders';query.setAttribute('aria-label','Search tools or folders');
 const box=node('div'),status=node('p','No pending changes','muted');
 let sort=toolsSortMode;
 const order=select([['default','Watch order'],['enabled','Enabled first'],['disabled','Disabled first']],sort,v=>{sort=toolsSortMode=v;draw()});
 order.setAttribute('aria-label','Sort by enabled selection');
 let applying=false;
 const apply=button('Apply changes',async()=>{
   if(busy||applying||!draft.size)return;
   applying=busy=true;view.inert=true;update();
   try{
     let body=data.filter(t=>draft.has(t.id)).map(t=>t.id+'='+(t.enabled?'1':'0')+','+(draft.get(t.id)?'1':'0')).join('\n');
     await api('tools/apply',body);
     // Update baseline only after the server acknowledges the transaction.
     for(let t of data)if(draft.has(t.id))t.enabled=draft.get(t.id);
     draft.clear();for(let t of data){let parent=data.find(p=>p.reference===t.parent);t.effective=t.enabled&&(!parent||parent.enabled)}draw();msg.textContent='Tool changes applied';
     applying=busy=false;view.inert=false;await render();
   }catch(e){msg.textContent=e.message}
   finally{applying=busy=false;view.inert=false;if(toolsDraft===state)update()}
 });
 const refresh=button('Refresh',()=>{if(!draft.size||confirm('Discard pending changes and reload saved tools?'))render()});
 const addon=button('Add-on Manager',()=>navigate('Add-on Manager'));
 let controls=node('div',undefined,'subnav');controls.append(apply,refresh,addon);
 view.append(node('p','Select tools, then Apply to save all changes. Effective shows the saved live state. Installed extensions are managed in Add-on Manager.','section-note'),controls,status);
 view.append(query,order,box);
 const state={pending:()=>draft.size};
 toolsDraft=state;
 const enabled=t=>draft.has(t.id)?draft.get(t.id):!!t.enabled;
 function update(){
    status.textContent=draft.size?draft.size+' pending change'+(draft.size===1?'':'s')+' · Apply to save':'No pending changes';
    apply.disabled=!draft.size||applying;refresh.disabled=applying;apply.textContent=draft.size?'Apply ('+draft.size+')':'Apply changes';
 }
 function draw(){
   let q=query.value.toLowerCase(),rows=data.filter(t=>[t.name,t.parent,t.effective?'Enabled':'Disabled'].join(' ').toLowerCase().includes(q));
   if(sort!=='default')rows.sort((a,b)=>(sort==='enabled'?Number(enabled(b))-Number(enabled(a)):Number(enabled(a))-Number(enabled(b))));
   box.replaceChildren();
   let t=table(['Tool','Parent','Effective','Enabled','Management'],rows.map(tool=>{
      let c=node('input');c.type='checkbox';c.checked=enabled(tool);c.disabled=locked(tool);c.setAttribute('aria-label','Enable '+tool.name);
      let cell=node('div'),tag=node('span',draft.has(tool.id)?'Pending':'','muted');cell.append(c,tag);
      c.onchange=()=>{if(c.checked===!!tool.enabled)draft.delete(tool.id);else draft.set(tool.id,c.checked);tag.textContent=draft.has(tool.id)?'Pending':'';update()};
      let dest=direct[tool.reference]||tool.parent||tool.name,b=restricted.has(tool.reference)&&!direct[tool.reference]?node('span','Local only','muted'):button('Open',()=>navigate(dest));
      return [tool.name,tool.parent,tool.effective?'Enabled':'Disabled',cell,b];
   }),box);
   t.classList.add('tool-policy');let header=t.querySelectorAll('th')[3];header.replaceChildren(button('Enabled '+(sort==='enabled'?'↓':sort==='disabled'?'↑':'↕'),()=>{
     sort=toolsSortMode=sort==='enabled'?'disabled':'enabled';order.value=sort;draw();
   }));header.setAttribute('aria-sort',sort==='enabled'?'descending':sort==='disabled'?'ascending':'none');
   update();
 }
 query.oninput=()=>{toolsSearch=query.value;draw()};draw();
}
function renderPowerCycles(view,d){
 view.append(node('h3','Power cycles since boot'),
  node('p','Awake '+(d.awake_seconds??'--')+' s / Saving '+(d.saving_seconds??'--')+' s / API timer wakes '+(d.api_timer_wakes??'--')+' / Grouped wakes '+(d.grouped_wakes??0)),
  node('p','Wi-Fi profile time (s) / Normal '+(d.wifi_normal_seconds??'--')+' / Performance '+(d.wifi_performance_seconds??'--')+' / Saving '+(d.wifi_modem_policy_seconds??'--')),
  node('p','BLE sampled time (s) / Normal '+(d.ble_normal_seconds??'--')+' / Performance '+(d.ble_performance_seconds??'--')+' / Saving '+(d.ble_saving_seconds??'--')),
  node('p','Motion panel start to ready '+(d.motion_panel_ms??'--')+' ms / Max '+(d.motion_panel_max_ms??'--')+' ms'),
  node('p','Saving entries '+d.saving_entries+' · CPU sleep attempts '+d.light_entries+' · Completed '+d.light_wakes+' · Aborted '+d.light_aborts),
  node('p','Motion CPU wakes '+d.motion_cpu_wakes+' · Motion screen restores '+d.motion_display_restores),
  node('p','Blocked periods '+d.sleep_blocked_periods+' · Last blocked by '+d.last_sleep_blocker+' · Last sleep error '+d.last_sleep_error),
  node('p','Short sleep bursts '+(d.short_sleep_bursts??0)+' / Frequent wakes '+(d.frequent_wakes??0)+' / Last trigger '+(d.burst_source||'None')),
  node('p','Motion bursts '+(d.motion_bursts??0)+' / Touch low skips '+(d.touch_low_skips??0)),
  node('p','Unclaimed Auto periods '+(d.idle_radio_periods??0)+' / Last candidates '+(d.idle_radio_last||'None')),
  node('p','Auto releases '+(d.idle_radio_released??0)+' / Skipped or failed '+(d.idle_radio_skipped??0)),
  node('p','GPIO8 edges '+d.motion_gpio_edges+' · Armed edges '+d.motion_armed_edges+' · Source changes '+d.motion_source_changes),
  node('p','Interrupt delivery '+(d.motion_verified?'confirmed':'unverified')+' · '+d.motion_test))
}
function renderBatteryTests(view,data){
 view.append(node('h3','Battery tests'))
 if(data.battery_test_active)view.append(node('p',data.battery_test_issue||'Running on watch'))
 if(!data.battery_tests?.length)view.append(node('p','Start and stop a test on the watch with USB unplugged and Panel stopped.'))
 for(const r of data.battery_tests||[]){
  const rate=r.drop_tenths_per_hour==null?'Rate needs 1 hour and a 2 point drop':(r.drop_tenths_per_hour/10).toFixed(1)+' percentage points/hour (estimate)'
  view.append(node('h4',r.smart_power?'Smart Power On · '+r.delay_minutes+' min delay':'Smart Power Off'),
   node('p',Math.floor(r.duration_ms/60000)+' min · '+r.start_percent+'% to '+r.end_percent+'% · '+rate),
   node('p','Screen off '+Math.floor(r.screen_off_ms/1000)+' s · Saving '+Math.floor(r.saving_ms/1000)+' s · Light sleep '+Math.floor(r.light_ms/1000)+' s'),
   node('p','Wakes '+r.wakes+' · Aborts '+r.aborts+' · Glances '+r.glances),
   node('p','Radios at start '+(r.radios_start||'Unknown')+' / End '+(r.radios_end||'Unknown')),
   node('p','Top blocker '+r.top_blocker+' ('+Math.floor(r.top_blocked_ms/1000)+' s)'))
 }
}
function renderScheduler(view,data){
 view.append(node('h3','Background scheduler'),
  node('p','Profile '+data.scheduler_profile+' · Saving passes '+data.scheduler_saving_passes),
  node('p','Jobs run / skipped '+data.scheduler_jobs_run+' / '+data.scheduler_jobs_skipped),
  node('p','Idle waits / signals '+data.scheduler_idle_waits+' / '+data.scheduler_signals),
  node('p','Requested last / max '+data.scheduler_last_request_ms+' / '+data.scheduler_max_request_ms+' ms'))
}
async function toolLogs(host,viewOnly){
 const levels=['Off','Fatal','Error','Warning','Info','Debug','Inherit'];
 const data=await api('logs'),global=data.sources.length-1;
 let events=data.events,source=global,through=5;
 const results=node('div'),controls=node('div'),config=node('div');
 function filtered(){
  return events.filter(e=>(source===global||e.source===source)&&e.level<=through)
   .map(e=>({...e,source:data.sources[e.source][0],level:levels[e.level]}))
 }
 function draw(){
  results.replaceChildren();
  let rows=filtered();
  results.append(node('p',rows.length+' matching events'+(data.next?' in loaded pages':'')));
  table(['Boot','Uptime ms','Tool','Level','Event','Duration ms'],rows.map(e=>[e.boot,e.uptime_ms,e.source,e.level,e.message,e.duration_ms]),results);
  if(data.next)results.append(button('Load older',()=>work(async()=>{await more();draw()},false)))
 }
 async function more(){
  let page=await api('logs/page/'+data.next);
  if(page.session!==data.session||events.length+page.events.length>128)throw Error('Log session changed. Refresh logs.');
  events.push(...page.events);data.next=page.next
 }
 function settings(){
  config.replaceChildren();
  if(viewOnly)return;
  let choice=data.sources[source][1];
  config.append(node('span','Record through '),select(levels.map((v,i)=>[i,v]).slice(0,source===global?6:7),choice,v=>choice=+v),
   button('Save level',()=>work(async()=>{await api('logs/level',source+'='+choice);data.sources[source][1]=choice},false)))
 }
 controls.append(node('span','Tool '),select(data.sources.map(([label],i)=>[i,i===global?'Global (all tools)':label]),source,v=>{source=+v;settings();draw()}),
  node('span',' Show through '),select(levels.map((v,i)=>[i,v]).slice(1,6),through,v=>{through=+v;draw()}),
  button('Refresh logs',()=>work(()=>toolLogs(host,viewOnly),false)),
  button('Export filtered JSON',()=>work(async()=>{
   while(data.next)await more();
   draw();
   let link=node('a'),url=URL.createObjectURL(new Blob([JSON.stringify(filtered(),null,2)],{type:'application/json'}));
   link.href=url;link.download='callisto-logs.json';link.click();setTimeout(()=>URL.revokeObjectURL(url),1000)
  },false)));
 host.replaceChildren(node('h3','Tool logging'),node('p',data.dropped+' dropped, '+data.overwritten+' overwritten. '+(data.flash_failed?'Flash history unavailable':data.pending?'Flash update pending':'Fatal and Error history on flash')),controls,config,results);
 settings();draw()
}
async function render(){if(!token||busy)return;if(rendering){rerender=true;return}rendering=true;view.inert=true;try{do{rerender=false;await closingShare;if(!token)break;await renderPage()}while(rerender&&token&&!busy)}finally{rendering=false;view.inert=false}}
async function renderPage(){if(!token||busy)return;let stamp=++seq;let name=tab;if(name!=='Date & Time')dateTimeLive=null;if(name!=='Tools Manager')toolsDraft=null;try{
 if(name==='Backup & Restore'){view.replaceChildren(node('h2',name));highlight('Settings');$('menu-toggle').textContent='☰ Backup & Restore';backupsView();return}
 if(name==='Saved Tags'){highlight(name);nfcLanding();return}
 if(name==='SD Manager'||name==='IDWallet'){busy=true;try{view.replaceChildren(node('h2',name));highlight(name);if(name==='SD Manager')await filesView();else await cardsView()}finally{busy=false}return}
 if(name==='Screen Share'){view.replaceChildren(node('h2',name));highlight(name);screenView();return}
 const endpoints={Dashboard:'status',Settings:'status','Date & Time':'time','Tools Manager':'tools','Layout Manager':'layout','Add-on Manager':'addons','Task Manager':'tasks','Memory Details':'memory',Diagnostics:'diagnostics','Network Activity Log':'network',WiFi:'wifi',GPS:'status',Bluetooth:'status',LoRa:'status',NFC:'status','Recent Tools':'recent-tools','Time Tools':'time-tools',Meshtastic:'mesh','API Tools':'profiles',Vault:'status','Installed add-on tools':'addons'};
 let data=await api(endpoints[name]||'tools');if(stamp!==seq)return;view.replaceChildren(node('h2',name));highlight(name);
 if(['WiFi','GPS','Bluetooth','LoRa','NFC'].includes(name)){
    let status=endpoints[name]==='status'?data:await api('status');if(stamp!==seq)return;
    if(name==='WiFi')row('AUTO WiFi',select([[0,'Off'],[1,'On']],data.autoconnect?1:0,v=>action('wifi/autoconnect',v)));
    radioView(name,status);
    if(name==='NFC'||name==='GPS'){let catalog=await api('tools');if(stamp!==seq)return;toolLinks(name,catalog,true)}
 }
 if(!endpoints[name]){toolLinks(name,data);return}
 if(name==='Installed add-on tools'){installedToolsView(data);return}
 if(name==='Dashboard'){syncSession(data.session_ms);let g=node('div',undefined,'grid'),f=node('div',undefined,'face'),date=new Date(data.clock_local);f.append(node('p','T-WATCH ULTRA'),node('strong',isNaN(date)?'--:--':date.toLocaleTimeString()),node('span',isNaN(date)?'Clock unavailable':date.toLocaleDateString()),node('p',data.battery+'% battery'));g.append(f);let p=node('div');p.append(node('h3','System health'),node('p',data.panel+' · '+data.address),node('p','Firmware '+data.firmware_version+' · '+data.firmware_edition+' · '+data.firmware_build.slice(0,12)),node('p','Battery '+data.battery+'%'+(data.charging?' · charging':'')),node('p','WiFi '+(data.wifi_connected?'connected':'not connected')+' · SD '+(data.sd_available?'ready':'unavailable')),node('p','CPU '+data.cpu+' MHz · '+data.core0+'% / '+data.core1+'%'),node('p','Weather: '+data.weather),node('p',data.forecast,'muted'));if(!viewOnly)p.append(button('Refresh weather',()=>action('weather/refresh','')));g.append(p);view.append(g,node('p','Browser-rendered face preview · not a live screen capture.','muted'));let shortcuts=node('div',undefined,'grid');for(let n of (viewOnly?['Screen Share','Memory Details','Diagnostics','Network Activity Log']:['Screen Share','SD Manager','Time Tools','GPS','Vault','Tools Manager','Diagnostics','Task Manager']))shortcuts.append(button(n,()=>{closeShare();seq++;tab=n;render()}));view.append(node('h3','Quick access'),shortcuts)}
 if(name==='Settings'){
    sessionInfo=data;view.append(node('p','Firmware '+data.firmware_version+' · '+data.firmware_edition+' · '+data.firmware_build.slice(0,12),'muted'));
    function slider(label,key,value){let b=node('input');b.type='range';b.min=1;b.max=255;b.value=value;let caption=()=>label+' · '+Math.round(Number(b.value)*100/255)+'%';row(caption(),b);b.oninput=()=>b.previousElementSibling.textContent=caption();b.onchange=()=>key==='brightness'?action('brightness',b.value):action('settings',key+'='+b.value)}
    function toggle(key,label,choices=[['0','Off'],['1','On']]){if(key in data)row(label,select(choices,data[key],v=>action('settings',key+'='+v)))}
    slider('Brightness','brightness',data.brightness);
    toggle('analog_face','Watch Face',[['0','Digital'],['1','Analog']]);toggle('format_12h','Time Format',[['0','24h'],['1','12h']]);
    for(let [k,label] of [['show_ampm','Display AM/PM'],['show_secs','Display Seconds'],['show_day','Show Day'],['show_date','Show Date'],['vibrate','Vibrate']])toggle(k,label);
    if('dim_timeout' in data)row('Dim Timer',select([[0,'Never'],[5000,'5 sec'],[30000,'30 sec'],[60000,'60 sec'],[300000,'5 min']],data.dim_timeout,v=>action('settings','dim_timeout='+v)));
    if('dim_brightness' in data)slider('Dimmed','dim_brightness',data.dim_brightness);
    row('Screen Off Idle Timer',select([['60000','1 min'],['300000','5 min'],['0','Never']],data.screenoff_ms,v=>action('screenoff',v)));
    row('Auto Lock Idle Timer',select([['300000','5 min'],['3600000','1 hour'],['0','Never']],data.autolock_ms,v=>action('autolock',v)));
    if('cpu_preference' in data)row('CPU Frequency',select([[0,'Auto'],[80,'80 MHz'],[160,'160 MHz'],[240,'240 MHz']],data.cpu_preference,v=>action('settings','cpu_preference='+v)));
    let powerSwitch=select([['0','Off'],['1','On']],data.powersave,v=>action('settings','powersave='+v));
    let powerRow=row('Smart Power Save Mode',powerSwitch),controls=node('div'),details=node('section');
    let more=button('Show',()=>{showPowerDetails=!showPowerDetails;syncDetails()});
    function syncDetails(){details.hidden=!showPowerDetails;more.textContent=showPowerDetails?'Hide':'Show';more.setAttribute('aria-expanded',String(showPowerDetails))}
    controls.style.cssText='display:flex;align-items:center;gap:8px';
    controls.append(powerSwitch,more);powerRow.append(controls);syncDetails();
    row('Start after',select([1,5,15,30,60].map(m=>[m,m+' min']),data.save_minutes,v=>action('settings','save_minutes='+v)));
    valueRow('Current power mode',data.power_mode);
    toggle('save_poll','Reduce idle polling');
    toggle('save_cpu','Adaptive CPU');
    toggle('save_wifi','Wi-Fi power saving');
    toggle('save_ble','Bluetooth power saving');
    toggle('save_nfc','NFC power saving');
    toggle('save_gps','GPS power saving');
    toggle('save_lora_rx','LoRa RX sleep (experimental)');
    view.append(node('p','Smart Power pauses idle GPS after 2 stationary minutes or 5 minutes without a fix. Tracking and active requests keep GPS.'));
    view.append(node('p','Smart Power turns off idle NFC even in On mode. A waiting read can resume on wake. Writes wait up to 60 seconds for a tag.'));
    view.append(node('p','Power Saving turns the screen off after the idle delay even when Screen Off is set to Never. The CPU sleeps automatically when safe. Adaptive CPU temporarily scales fixed clocks between 80 and 240 MHz during power saving. Wake restores the saved setting. Panel and USB SD pause power saving. Normal Wi-Fi uses minimum modem sleep. Wi-Fi power saving allows maximum modem sleep when connected and idle, with a 10-beacon listen interval. After a tool finishes, the watch waits five seconds before returning to maximum sleep. This option also reduces idle polling, spaces out retries and releases unused Auto stations. LAN Panel, Wi-Fi scans, monitoring and ESP-NOW request full performance. Bluetooth power saving slows idle Mouse advertising. Connected Mouse, GATT and scans keep their timing. Slower polling also requires Reduce idle polling.'));
    while(powerRow.nextSibling)details.append(powerRow.nextSibling);
    view.append(details);
    toggle('motion_wake','Motion Wake');view.append(node('p','In active Smart Power, motion shows the watch face for 5 seconds. Touch or press a button to fully wake the watch.'));view.append(button('Date & Time',()=>navigate('Date & Time')));toggle('screenshot','Screenshot long press');
    view.append(node('h3','Management'),button('Backup & Restore',()=>navigate('Backup & Restore')));
 }
 if(name==='Tools Manager')toolsManagerView(data);
 if(name==='Task Manager')taskManagerView(data);
 if(name==='Layout Manager'){let tools=await api('layout/tools'),status=await api('layout/status'),defaults=await api('layout/default');if(stamp===seq)layoutView(data,tools,status,defaults)}
 if(name==='Recent Tools')recentToolsView(data);
 if(name==='Time Tools')timeToolsView(data);
 if(name==='GPS'){try{let gps=await api('gps/status');if(stamp===seq)gpsStatusView(gps)}catch(e){view.append(node('p',e.message,'muted'))}}
 if(name==='WiFi')wifiView(data);
 if(name==='Meshtastic')meshView(data);
 if(name==='Memory Details'){
   let stats=await api('status');if(stamp!==seq)return;
   const kib=v=>Number.isFinite(v)?(v/1024).toFixed(1)+' KiB':'Unavailable';
   const tracked=data.reduce((n,x)=>n+x.bytes,0),stacks=data.reduce((n,x)=>n+x.stack,0);
   const dispersion=stats.heap?Math.round(100*(1-stats.largest/stats.heap)):0;
   view.append(node('p',stats.memory_simulated?'Simulated values':'SRAM and PSRAM heap regions sampled by diagnostics; owner bytes are PSRAM payloads only.'));
   let g=node('div',undefined,'grid');
   for(let [label,v] of [['Internal heap capacity',stats.heap_capacity],['Used internal heap',stats.heap_used],['Free internal SRAM',stats.heap],['Largest internal block',stats.largest],['Lowest free SRAM',stats.min_heap],['PSRAM heap capacity',stats.psram_capacity],['Used PSRAM',stats.psram_used],['Free PSRAM',stats.psram],['Largest PSRAM block',stats.psram_largest],['Lowest free PSRAM',stats.psram_min],['Tracked PSRAM payload',tracked],['Unattributed PSRAM (est.)',Math.max(0,stats.psram_used-tracked)],['Tracked task stacks',stacks]])g.append(metric(label,kib(v)));
   g.append(metric('Internal free blocks',stats.heap_free_blocks??'Unavailable'),metric('Free-block dispersion',dispersion+'%'));
   g.append(metric('UI stack capacity',kib(stats.ui_stack_capacity)),metric('UI stack peak usage',stats.ui_stack_sampled?kib(stats.ui_stack_peak_used)+' ('+stats.ui_stack_peak_percent+'%)':'Pending'),metric('UI stack minimum headroom',stats.ui_stack_sampled?stats.ui_stack+' B':'Pending'),metric('UI stack status',stats.ui_stack_status??'Pending'));view.append(g);
   if(stats.ui_stack_status==='Warning'||stats.ui_stack_status==='Critical')view.append(node('p','Low UI stack headroom: '+stats.ui_stack+' B. Informational only.','danger'));
   if(!stats.heap_capacity)view.append(node('p','Waiting for the first memory sample. Refresh in a moment.','muted'));
   else if(stats.largest<40960)view.append(node('p','Low contiguous internal SRAM; BLE requires a 40 KiB block after Wi-Fi is released.','danger'));
   view.append(node('p','Untracked heap includes system, radio/TLS, LVGL, driver and application allocations. Heap capacity excludes fixed memory outside the heap.'));
   const comparison=node('div');
   function compare(){
     comparison.replaceChildren();
     if(!memoryBaseline){comparison.append(node('p','No baseline captured. Capture before testing and refresh afterward.'));return}
     if(stats.uptime_ms<memoryBaseline.uptime_ms||stats.firmware_build!==memoryBaseline.firmware_build){comparison.append(node('p','Baseline belongs to an earlier boot/build. Capture a new baseline.'));return}
     const delta=v=>(v>=0?'+':'')+kib(v);
     comparison.append(node('p','Baseline at '+Math.floor(memoryBaseline.uptime_ms/1000)+' s uptime; current '+Math.floor(stats.uptime_ms/1000)+' s.'));
     table(['Metric','Change'],[['Free internal SRAM',delta(stats.heap-memoryBaseline.heap)],['Largest internal block',delta(stats.largest-memoryBaseline.largest)],['Used internal heap',delta(stats.heap_used-memoryBaseline.heap_used)],['Free PSRAM',delta(stats.psram-memoryBaseline.psram)],['Tracked PSRAM',delta(tracked-memoryBaseline.tracked)]],comparison);
   }
   view.append(button('Capture baseline',()=>{memoryBaseline={uptime_ms:stats.uptime_ms,firmware_build:stats.firmware_build,heap:stats.heap,largest:stats.largest,heap_used:stats.heap_used,psram:stats.psram,tracked};compare()}),button('Refresh / compare',()=>render()),button('Clear baseline',()=>{memoryBaseline=null;compare()}),comparison);compare();
   view.append(node('h3','Tracked tool allocations'),node('p','Bytes and peak are explicitly tracked PSRAM. Stack is reserved worker stack, not total application SRAM.'));
   table(['Owner','PSRAM bytes','Peak PSRAM','Stack bytes','Failures'],data.map(x=>[x.name,x.bytes,x.peak,x.stack,x.failures]));
 }
 if(name==='Diagnostics'){let logs=node('div');logs.append(button('Tool logging',()=>work(()=>toolLogs(logs,viewOnly),false)));view.append(logs);let crashes=data.crash_history||[];view.append(node('h3','Crash History'),node('p',data.crash_history_saved?'Internal flash history; newest first.':'Flash history unavailable or latest save failed.'),button('Download crash history',()=>saveDownload('watch-crash-history.json',JSON.stringify(crashes,null,2))));if(!crashes.length)view.append(node('p','No recorded abnormal resets.'));for(let c of crashes){view.append(node('h4','#'+c.sequence+' · '+c.reason),node('p','Build: '+c.build+' | '+c.tool+' / '+c.screen),node('p','UI: '+c.ui_stage+' | Storage: '+c.storage_tool+' / '+c.storage_stage),node('p','Uptime: '+c.uptime_ms+' ms | SRAM: '+c.heap+' B | PSRAM: '+c.psram+' B | UI stack: '+c.ui_stack+' B'))}view.append(button('Download diagnostics',()=>saveDownload('watch-diagnostics.json',JSON.stringify(data,null,2))),node('p','Reset: '+data.reset+' · Maximum UI gap: '+data.max_ui_gap_ms+' ms · Stalls: '+data.stalls));renderPowerCycles(view,data);renderBatteryTests(view,data);renderScheduler(view,data);view.append(node('h3','Performance'));for(let k of ['scroll_frames','scroll_gap_ms','scroll_max_gap_ms','scroll_slow_gaps','scroll_render_ms','scroll_max_render_ms','scroll_refresh_ms','scroll_max_refresh_ms','scroll_layout_ms','scroll_max_layout_ms','scroll_display_ms','scroll_max_display_ms','scroll_other_ms','scroll_max_other_ms','scroll_gap_samples','handler_refresh_ms','handler_max_refresh_ms','handler_other_ms','handler_max_other_ms','qspi_dma_band_bytes','qspi_render_strip_limit_bytes','qspi_flushes','qspi_completed','qspi_dropped','qspi_dropped_paused','qspi_dropped_unavailable','qspi_dropped_invalid','qspi_dropped_failed','qspi_timeouts','qspi_errors','qspi_recoveries','qspi_max_submit_us','qspi_max_wait_us','qspi_max_queue_to_reap_us','qspi_pixel_kib','ui_stack','ui_stack_capacity','ui_stack_peak_used','ui_stack_peak_percent','ui_stack_sampled','ui_stack_status','max_slice_ms','sd_lifecycle','sd_generation','sd_local_users','sd_usb_users','sd_upload_reserved','sd_usb_handover','sd_mounts','sd_ejects','sd_removals','sd_priority_advances','sd_background_jobs','sd_normal_jobs','sd_interactive_jobs','sd_critical_jobs','sd_allocation_failures','sd_pending','sd_failures','sd_max_job_ms','sd_timing_samples','sd_max_wait_ms','sd_avg_wait_ms','sd_avg_job_ms','sd_peak_pending','sd_peak_bytes','sd_write_bytes','sd_write_elapsed_ms','sd_write_calls','sd_write_failures','sd_media','sd_usb','radio_job','radio_failure','radio_stage','radio_rejections','radio_lock_timeouts','power_mode','saving_seconds','power_stage','power_blockers','power_owners','cpu_mhz','cpu_preference','cpu_temporary','cpu_restore_pending','cpu_smart_entries','cpu_smart_restores','cpu_smart_boosts','cpu_smart_failures','gps_power_state','gps_stationary_ms','gps_suspensions','gps_restores','gps_last_navigation_ms','motion_profile','motion_glance','motion_glances','motion_arms','motion_arm_failures','motion_events','motion_sleep_events','motion_sensor_id','motion_irq_services','motion_irq_wakes','motion_unmatched_wakes','motion_checks','motion_recoveries','motion_display_requests','motion_display_restores','lora_sleeps','lora_wakes','lora_errors','nfc_power_state','nfc_consumer','ble_power_state','ble_link_requested','ble_link_applied','ble_link_interval_us','ble_link_latency','ble_link_requests','ble_link_accepted','ble_link_failures','ble_link_timeouts','ble_link_retry_ms','ble_link_pending','ble_consumer','ble_operation','ble_idle_entries','ble_slow_advertising_entries','ble_restores','ble_failures','ble_cooldown_ms','wifi_power_state','wifi_mode','wifi_connected','wifi_saving_enabled','wifi_saving_eligible','wifi_requested','wifi_driver','wifi_consumer','wifi_last_demand','wifi_last_error','wifi_retry_seconds','wifi_power_reason','wifi_last_wake','wifi_performance_seconds','wifi_normal_seconds','wifi_modem_policy_seconds','wifi_listen_beacons','wifi_cooldown_ms','wifi_fallbacks','wifi_fallback_seconds','wifi_idle_entries','wifi_restores','wifi_idle_reconnects','wifi_power_failures','prior_blockers','blocked_since_boot','battery_samples','idle_seconds_left','last_wake','next_wake','next_wake_seconds','light_seconds','light_entries','light_aborts'])view.append(node('p',k+': '+data[k]));table(['Stage','Last','Max','Count'],data.stages.map(x=>[x.name,x.last_ms,x.max_ms,x.count]));view.append(node('h3','LVGL screen performance'));table(['Screen','Frames','Gaps','Slow gaps','Max gap ms','Refresh ms','Layout ms','Display ms','Other ms'],(data.lvgl_screens||[]).map(x=>[x.screen,x.frames,x.gaps,x.slow_gaps,x.max_gap_ms,x.max_refresh_ms,x.max_layout_ms,x.max_display_ms,x.max_other_ms]));view.append(node('h3','Slow LVGL callbacks'),node('p',data.lvgl_timer_trace?'Top eight callback/screen pairs over 20 ms; address is a firmware symbol address.':'Callback tracing unavailable in this build.'));table(['Screen','Callback type','Address','Count ≥20 ms','Max ms'],(data.lvgl_slow_timers||[]).map(x=>[x.screen,x.kind,x.callback,x.count_over_20ms,x.max_ms]));view.append(node('h3','Panel session actions'),node('p','Accepted requests only; 202 means queued, not completed. No payloads or secrets are recorded.'));table(['Operation','Uptime ms','HTTP'],(data.panel_actions||[]).map(x=>[x.operation,x.uptime_ms,x.status]))}
 if(name==='Network Activity Log'){let filter=node('input');filter.placeholder='Filter by tool, host or protocol';let state=select([['all','All'],['yes','Allowed'],['no','Denied']],'all',()=>draw());view.append(filter,state);let box=node('div');view.append(box);function draw(){let q=filter.value.toLowerCase(),rows=data.filter(x=>([x.tool,x.destination,x.protocol].join(' ').toLowerCase().includes(q))&&(state.value==='all'||x.allowed===(state.value==='yes')));box.replaceChildren();table(['Time','Tool','Destination','Protocol','Allowed','Count'],rows.map(x=>[x.time,x.tool,x.destination,x.protocol,x.allowed?'Yes':'No',x.count]),box)}filter.oninput=draw;draw()}
 if(name==='Vault'){busy=true;try{await vaultView(data)}finally{busy=false}}
 if(name==='Add-on Manager')addonsView(data);
 if(name==='API Tools')profilesView(data);
 if(name==='Date & Time')timeView(data);

 }catch(e){msg.textContent=e.message}}
setInterval(()=>{if(token&&!$('idle-prompt').open&&!document.hidden&&!busy&&!rendering&&tab==='Dashboard')render()},10000);
window.addEventListener('hashchange',scanLogin);
scanLogin();
</script></body></html>)HTML";

