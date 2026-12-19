// Standalone test of the firmware's embedded Panel script. Run with Node 18+.
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const script = fs.readFileSync(path.join(__dirname,'../../src/panel_page.h'),'utf8')
  .split('<script>')[1].split('</script>')[0]
new Function(script)

class Element {
  constructor(tag){ this.tag=tag; this.children=[]; this.dataset={} }
  append(...nodes){ this.children.push(...nodes) }
  replaceChildren(...nodes){ this.children=nodes }
  all(){ return [this,...this.children.flatMap(n=>n.all())] }
  button(text){ return this.all().find(n=>n.tag==='button' && n.textContent===text) }
  choose(i){this.value=i;this.onchange()}
  click(){assert.equal(this.download,'callisto-logs.json')}
}
let exported
const calls=[]
const event={source:0,level:3,message:'Invalid tile',boot:10,uptime_ms:15,duration_ms:7}
async function api(route,body){
  calls.push([route,body])
  if(route==='logs')return {session:10,sources:[['Maps',6],['Panel',6],['Global',3]],
    events:[event,{...event,source:1}],next:42,dropped:0,overwritten:0}
  if(route==='logs/page/42')return {session:10,events:[{...event,level:5}],next:0}
  assert.equal(route,'logs/level')
}
const helpers=script.split('\n').filter(line=>/^(const node=|function (button|select|table)\()/.test(line))
const source=script.slice(script.indexOf('async function toolLogs('),script.indexOf('async function render(){'))
const toolLogs=new Function('document','Node','Element','api','work','URL','setTimeout',
  helpers.join('\n')+'\n'+source+'\nreturn toolLogs')(
  {createElement:t=>new Element(t)},Element,Element,api,fn=>fn(),
  {createObjectURL(blob){exported=blob;return 'test'}},()=>{})

function testPowerCycles(){
  const code=script.slice(script.indexOf('function renderPowerCycles('),script.indexOf('function renderBatteryTests('))
  const render=new Function('document',helpers.join('\n')+'\n'+code+'\nreturn renderPowerCycles')(
    {createElement:t=>new Element(t)})
  const view=new Element('div')
  render(view,{short_sleep_bursts:2,frequent_wakes:1,burst_source:'Motion',motion_bursts:1,
    touch_low_skips:3,idle_radio_periods:2,idle_radio_last:'BLE',idle_radio_released:1,idle_radio_skipped:0,awake_seconds:62,saving_seconds:141,api_timer_wakes:1,
    ble_normal_seconds:1,ble_performance_seconds:2,ble_saving_seconds:8,
    wifi_normal_seconds:4,wifi_performance_seconds:2,wifi_modem_policy_seconds:23,
    motion_panel_ms:125,motion_panel_max_ms:162,saving_entries:2,light_entries:0,light_wakes:0,light_aborts:0,
    motion_cpu_wakes:0,motion_display_restores:3,sleep_blocked_periods:1,
    last_sleep_blocker:'Radio | Active BLE',last_sleep_error:0,motion_gpio_edges:8,
    motion_armed_edges:1,motion_source_changes:0,motion_backup_moves:2,
    motion_verified:false,motion_test:'Not tested'})
  const text=view.children.map(n=>n.textContent).join(' ')
  assert.match(text,/Short sleep bursts 2.*Last trigger Motion.*Touch low skips 3.*Last candidates BLE.*Auto releases 1/)
  assert.match(text,/Awake 62 s.*Saving 141 s.*API timer wakes 1/)
  assert.match(text,/Normal 4.*Performance 2.*Saving 23.*ready 125 ms.*Max 162 ms/)
  assert.match(text,/BLE sampled time.*Normal 1.*Performance 2.*Saving 8/)
  assert.match(text,/Saving entries 2.*CPU sleep attempts 0.*Motion CPU wakes 0.*Motion screen restores 3/)
  assert.match(text,/Active BLE.*unverified/)
  assert.doesNotMatch(text,/undefined|NaN/)
}
testPowerCycles()

function testBatteryReports(){
  const code=script.slice(script.indexOf('function renderBatteryTests('),script.indexOf('function renderScheduler('))
  const render=new Function('document',helpers.join('\n')+'\n'+code+'\nreturn renderBatteryTests')(
    {createElement:t=>new Element(t)})
  const view=new Element('div')
  const sample={duration_ms:3600000,start_percent:81,end_percent:78,screen_off_ms:3599000,
    saving_ms:0,light_ms:0,wakes:0,aborts:0,glances:1,top_blocker:'None',top_blocked_ms:0,
    smart_power:false,radios_start:"Wi-Fi BLE",radios_end:"BLE",drop_tenths_per_hour:30}
  render(view,{battery_tests:[sample,{...sample,smart_power:true,delay_minutes:5,
    end_percent:80,drop_tenths_per_hour:null,light_ms:2500000,saving_ms:3000000}]})
  const text=view.children.map(n=>n.textContent).join(' ')
  assert.match(text,/Radios at start Wi-Fi BLE .*End BLE/)
  assert.match(text,/Smart Power Off.*3\.0 percentage points\/hour/)
  assert.match(text,/Smart Power On.*Rate needs.*Light sleep 2500 s/)
  assert.doesNotMatch(text,/undefined|NaN/)
}
testBatteryReports()

function testScheduler(){
  const code=script.slice(script.indexOf('function renderScheduler('),script.indexOf('async function toolLogs('))
  const render=new Function('document',helpers.join('\n')+'\n'+code+'\nreturn renderScheduler')(
    {createElement:t=>new Element(t)})
  const view=new Element('div')
  render(view,{scheduler_profile:'Performance',scheduler_saving_passes:7,
    scheduler_jobs_run:9,scheduler_jobs_skipped:18,scheduler_idle_waits:22,
    scheduler_signals:0,scheduler_last_request_ms:3,scheduler_max_request_ms:50})
  assert.deepEqual(view.children.map(n=>n.textContent),['Background scheduler',
    'Profile Performance · Saving passes 7','Jobs run / skipped 9 / 18',
    'Idle waits / signals 22 / 0','Requested last / max 3 / 50 ms'])
}
testScheduler()

async function testMaintenance(){
  const code=script.slice(script.indexOf('async function sdMaintenance('),script.indexOf('let sdClipboard='))
  const summary='Maps: 9 created, 2 existing, 0 failed.'
  const alerts=[]
  let result={status:'Maintenance completed',maintenance_result:summary}
  const run=new Function('api','alert','msg',
    "let folder='/maps',filePage=2;"+code+";return async()=>{await sdMaintenance('initialize');return [folder,filePage]}")(
    async(route,body)=>{
      if(route==='sd/status')return result
      assert.equal(route,'sd/initialize')
      assert.equal(body,'')
    },s=>alerts.push(s),{})
  assert.deepEqual(await run(),['/',0])
  assert.deepEqual(alerts,['Maintenance completed\n'+summary])
  result={status:'Maintenance failed',maintenance_result:'File blocks folder: /maps/cache'}
  await assert.rejects(run(),/File blocks folder: \/maps\/cache/)
  assert.equal(alerts.length,1)
}
async function testLogin(){
  const source=script.slice(script.indexOf('async function signIn('),script.indexOf("$('stop').onclick="))
  const inputs={},get=id=>inputs[id]??={value:'',querySelectorAll:()=>[]}
  const location={protocol:'https:',pathname:'/',hash:''},calls=[]
  const history={replaceState(_data,_title,path){assert.equal(path,'/');location.hash=''}}
  const login=new Function('$','location','history','fetch',[
    "let token='',tab='',sessionInfo,viewOnly=false,msg={},renders=0;",
    "function render(){renders++} function logout(){token=''} function syncSession(){}",
    "function proxyError(){return ''} async function api(){return {view_only:true,session_ms:1800000}}",
    source,"return {scanLogin,logout,stats:()=>({renders,viewOnly,tab})}"
    ].join('\n'))(get,location,history,async(route,options)=>{
      assert.equal(location.hash,'')
      assert.equal(options.method,'POST')
      assert.equal(options.redirect,'error')
      calls.push([route,options.body])
      return {ok:true,text:async()=>'f'.repeat(32)}
    })
  location.hash='#pair=bad'
  await login.scanLogin()
  assert.equal(calls.length,0)
  location.hash='#pair='+'c'.repeat(64)
  await login.scanLogin()
  assert.deepEqual(calls,[['/api/pair','c'.repeat(64)]])
  assert.deepEqual(login.stats(),{renders:1,viewOnly:true,tab:'Dashboard'})
  await login.scanLogin()
  assert.equal(calls.length,1)
  login.logout()
  get('username').value='test';get('password').value='sample';get('token').value='012345'
  await get('connect').onclick()
  assert.deepEqual(calls[1],['/api/login','test\nsample\n012345'])
  assert.equal(login.stats().renders,2)
}
async function testLocationShare(){
  const source=script.slice(script.indexOf('function locationShareView('),script.indexOf('function gpsStatusView('))
  const holder=new Element('div'),sent=[]
  let success
  const setup=new Function('view','node','button','api','navigator','window','document',
    "let seq=1,token='session',viewOnly=true,queued=0;"+source+
    ";return {render:locationShareView,manage(){viewOnly=false},leave(){seq++}}")
  const widget=setup(holder,t=>new Element(t),(label,fn)=>Object.assign(new Element('button'),{textContent:label,onclick:fn}),
    async(...args)=>sent.push(args),{geolocation:{getCurrentPosition(fn){success=fn}}},{isSecureContext:true},{hidden:false})
  widget.render()
  assert.equal(holder.children.length,0)
  widget.manage()
  widget.render()
  assert.equal(success,undefined)
  const share=holder.button('Share location once'),clear=holder.button('Clear shared location')
  const sample={coords:{latitude:1,longitude:-2,accuracy:12.2},timestamp:Date.now()}
  share.onclick()
  success({...sample,timestamp:Date.now()-12000})
  assert.equal(sent.length,0)
  share.onclick()
  success(sample)
  assert.equal(sent[0][0],'gps/hint')
  assert.deepEqual(sent[0][1].split('\n').slice(0,3),['91000000','178000000','13'])
  share.onclick()
  await clear.onclick()
  success(sample)
  assert.deepEqual(sent[1],['gps/hint','clear'])
  share.onclick()
  widget.leave()
  success(sample)
  assert.equal(sent.length,2)
}
async function test(){
  await testLocationShare()
  await testLogin()
  const controls={},get=id=>controls[id]??={open:false,shows:0,showModal(){this.open=true;this.shows++},close(){this.open=false}}
  let now=0,extensions=0,ended=false,fail=false,check={session_ms:0,idle_ms:0}
  const sessionSource=script.slice(script.indexOf('let sessionWarned='),script.indexOf('setInterval(sessionTick,'))
  const session=new Function('$','Date','api','logout',`
    let token='active',tab='Dashboard',nfcDeadline=0,viewOnly=false,expiry=0,msg={},closeShare=()=>{};
    ${sessionSource}
    return {syncSession,sessionTick,checkSession}`)(get,{now:()=>now},async(route,body)=>{
      if(route==='session/check')return check
      assert.equal(route,'session/extend')
      assert.equal(body,'')
      extensions++
      if(fail)throw Error('Watch busy')
      return {session_ms:2100000}
    },()=>{ended=true})
  session.syncSession(1800000)
  now=1499999;session.sessionTick()
  const prompt=get('session-prompt')
  assert(!prompt.open)
  now++;session.sessionTick()
  assert(prompt.open)
  get('session-later').onclick();session.sessionTick()
  assert(!prompt.open&&prompt.shows===1&&extensions===0)
  await Promise.all([get('extend').onclick(),get('extend').onclick()])
  assert.equal(extensions,1)
  assert.match(get('connection').textContent,/35m 0s/)
  now+=1800000;session.sessionTick()
  assert(prompt.open&&prompt.shows===2)
  fail=true;await get('session-confirm').onclick()
  assert(prompt.open&&get('session-error').textContent==='Watch busy')
  fail=false;await get('session-confirm').onclick()
  assert(!prompt.open&&!ended)
  check={session_ms:2000000,idle_ms:0}
  await session.checkSession()
  assert(get('idle-prompt').open)
  check.idle_ms=300000
  await get('check-session').onclick()
  assert(!get('idle-prompt').open)
  check.session_ms=0
  now+=2100000;session.sessionTick()
  await Promise.resolve()
  assert(ended)
  await testMaintenance()
  const drainSource=script.slice(script.indexOf('async function drainBinary('),script.indexOf('function uploadCRCState('))
  const drain=new Function('request',drainSource+';return drainBinary')(
    async()=>({value:{state:'failed',written:65536,error:'Staged size mismatch after close'}}))
  await assert.rejects(drain(),e=>e.confirmed===65536&&e.message==='Staged size mismatch after close')
  const send=new Function('request',drainSource+';return sendBinaryFrame')(async path=>{
    if(path==='data/upload/binary')throw Object.assign(Error('Upload unavailable or failed'),{httpStatus:409})
    return {value:{state:'failed',written:0,error:'Short SD write'}}
  })
  await assert.rejects(send('second frame'),e=>e.confirmed===0&&e.message==='Short SD write')
  // Exercise a complete 12.2 MiB transfer at the reported block boundary.
  const buildTransfer=new Function('request','setTimeout','$',`
    let transferCanceled=false,token='session',uploadPauseRequested=false;
    ${drainSource}
    return transferFrame`)
  const uploadSource=script.slice(script.indexOf('function uploadProgress('),script.indexOf('async function readParts('))
  const makeUpload=new Function('request','job','crypto','setTimeout','$','performance',
    "let transferCanceled=false,token='session',uploadPauseRequested=false,uploadResumeRequested=false,fatMax=4294967295,msg={};\n"+uploadSource+"\nreturn uploadFile")
  const size=12792627,failure=3342336,bytes=Buffer.alloc(size)
  for(let i=0;i<size;i++)bytes[i]=i&255
  const file=new Blob([bytes])
  for(const frameSize of [65536,131072])for(const lostReply of [true,false]){
    let clock=0
    let writes=0,received=0,attempted=false,checks=0,published=false
    const state=()=>({value:{frame_bytes:frameSize,state:'ready',received,written:received,inflight:0,active:true,upload_id:12}})
    const upload=makeUpload(async(route,frame)=>{
      if(route==='data/upload/status'){checks++;return state()}
      assert.equal(route,'data/upload/binary')
      const block=Buffer.from(await frame.arrayBuffer()),first=block.indexOf(10),second=block.indexOf(10,first+1)
      const [offset,crc,id]=block.toString('utf8',first+1,second).split('|').map(Number)
      assert(clock>=offset*1000/(150*1024))
      assert.equal(offset,received)
      assert.equal(id,12)
      assert(Number.isInteger(crc))
      const data=block.subarray(second+1)
      const expected=attempted||offset<262144?65536:frameSize
      assert(data.equals(bytes.subarray(offset,offset+expected)))
      if(offset<=failure&&offset+expected>failure&&!attempted){
        attempted=true
        if(lostReply){received+=data.length;writes++}
        throw Object.assign(Error('Proxy 502'),{httpStatus:502})
      }
      received+=data.length;writes++
      return state()
    },async(route,path,...args)=>{
      assert.equal(path,'/Temp2/example.zip')
      if(route==='upload/probe')throw Error('No matching recovery checkpoint')
      if(route==='upload/begin'){assert.equal(args[2].length,64);return}
      assert.equal(route,'upload/end')
      assert.deepEqual(args,[size,3766894494])
      published=true
    },require('node:crypto').webcrypto,(fn,ms)=>{clock+=ms;fn()},get,{now:()=>clock})
    await upload(file,'/Temp2/example.zip')
    assert(published&&attempted&&checks===3&&received===size&&writes>=Math.ceil(size/frameSize))
    assert.match(get('upload-retry').textContent,/HTTP 502/)
  }
  if(process.env.PANEL_LARGE_TEST==='1'){
    const total=512*1024*1024+17
    const source={size:total,slice:(a,b)=>new Blob([new Uint8Array(Math.min(b,total)-a)])}
    let offset=0,posts=0,published=false
    const large=makeUpload(async(route,frame)=>{
      if(route==='data/upload/binary'){
        const header=await frame.slice(0,96).text()
        const start=header.indexOf('\n')+1,end=header.indexOf('\n',start)
        assert.equal(Number(header.slice(start,end).split('|')[0]),offset)
        assert.equal(frame.size-end-1,Math.min(offset<262144?65536:131072,total-offset))
        offset+=frame.size-end-1
        posts++
      }else assert.equal(route,'data/upload/status')
      return {value:{active:true,state:'ready',upload_id:13,inflight:0,frame_bytes:131072,written:offset,received:offset}}
    },async(route,path,...args)=>{
      if(route==='upload/probe')throw Error('No matching recovery checkpoint')
      if(route==='upload/begin')return
      assert.equal(route,'upload/end')
      assert.deepEqual(args,[total,3841456350])
      published=true
    },require('node:crypto').webcrypto,fn=>fn(),get,performance)
    await large(source,'/Temp2/large.bin')
    assert(published&&offset===total&&posts===4099)
    console.log('512 MiB + 17 bytes mock upload passed with 4099 POSTs and matching full CRC')
  }
  const changed=buildTransfer(async route=>{
    if(route==='data/upload/binary')throw Object.assign(Error('Gateway'),{transport:true})
    return {value:{state:'ready',active:true,upload_id:99,written:0,received:0}}
  },fn=>fn(),get)
  await assert.rejects(changed({},12,0,65536,()=>{}),/changed/)
  let attempts=0
  const unavailable=buildTransfer(async route=>{
    if(route==='data/upload/binary'){attempts++;throw Object.assign(Error('Unavailable'),{httpStatus:503})}
    return {value:{state:'ready',active:true,upload_id:12,written:0,received:0}}
  },fn=>fn(),get)
  await assert.rejects(unavailable({},12,0,65536,()=>{}),/Unavailable/)
  assert.equal(attempts,4)
  let polls=0
  const full=buildTransfer(async route=>{
    if(route==='data/upload/binary')return {value:{state:'pending',inflight:2,active:true,upload_id:12,written:0,received:65536}}
    polls++
    if(polls===1)throw Object.assign(Error('Gateway'),{httpStatus:504})
    return {value:{state:'ready',active:true,upload_id:12,written:65536,received:65536}}
  },fn=>fn(),get)
  assert.equal((await full({},12,0,65536,()=>{})).written,65536)
  assert.equal(polls,2)
  assert.equal((await full({},12,0,65536,()=>{})).queueFull,true)
  const pollCode=script.slice(script.indexOf('async function jobBody('),script.indexOf('async function work('))
  const makeJob=new Function('request','Date','setTimeout','$',
    'let transferCanceled=false,currentJob;'+pollCode+';return jobBody')
  for(const stalled of [false,true]){
    let time=0,reads=0,cancelled=false
    const poll=makeJob(async route=>{
      if(route==='data/upload/end')return {value:'7'}
      if(route==='data/cancel'){cancelled=true;return}
      assert.equal(route,'data/result/7')
      if(++reads===8)return {code:200,value:'complete'}
      return {code:202,value:'Verified '+(stalled?1:reads)*67108864}
    },{now:()=>time},fn=>{time+=40000;fn()},get)
    if(stalled)await assert.rejects(poll('upload/end',''),/expired/)
    else assert.equal(await poll('upload/end',''),'complete')
    assert.equal(cancelled,stalled)
  }
  const host=new Element('div')
  await toolLogs(host,true)
  assert(!host.button('Save level'))
  await toolLogs(host,false)
  const picks=()=>host.all().filter(n=>n.tag==='select')
  assert.equal(picks()[2].children.length,6)
  picks()[0].choose(0)
  assert.equal(picks()[2].children.length,7)
  picks()[2].choose(5)
  await host.button('Save level').onclick()
  assert.deepEqual(calls.at(-1),['logs/level','0=5'])
  picks()[1].choose(3)
  await host.button('Export filtered JSON').onclick()
  assert.equal(calls.at(-1)[0],'logs/page/42')
  assert.deepEqual(JSON.parse(await exported.text()),[{...event,level:'Warning',source:'Maps'}])
  assert(!host.button('Load older'))
  console.log('Panel QR and manual login, session pause/extension, 64/128 KiB upload recovery, queue drain, verification timeout, SD initialization results, logging controls, pagination, filtering and JSON export passed')
}
test().catch(e=>{console.error(e);process.exitCode=1})
