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
async function test(){
  const controls={},get=id=>controls[id]??={open:false,shows:0,showModal(){this.open=true;this.shows++},close(){this.open=false}}
  let now=0,extensions=0,ended=false,fail=false
  const sessionSource=script.slice(script.indexOf('let sessionWarned='),script.indexOf('setInterval(sessionTick,'))
  const session=new Function('$','Date','api','logout',`
    let token='active',viewOnly=false,expiry=0,msg={};
    ${sessionSource}
    return {syncSession,sessionTick}`)(get,{now:()=>now},async(route,body)=>{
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
  now+=2100000;session.sessionTick()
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
  console.log('Panel session extensions, SD initialization results, logging controls, pagination, filtering and JSON export passed')
}
test().catch(e=>{console.error(e);process.exitCode=1})
