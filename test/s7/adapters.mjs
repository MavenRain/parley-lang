/* Exercise the fixed adapters through their SDK event interfaces. */
import assert from 'node:assert/strict';
import { providerTurn, checkSite, readFrames } from '../../runtime/runner.mjs';
import { descriptor, fixture, question, answer, bytes, delta, message, update, completed,
         assistant, end, hidden, sleep, models } from './fixtures.mjs';

const decode = new TextDecoder('utf-8', {fatal:true, ignoreBOM:true});
const labels = ['Refused','TimedOut','Over','Limited','Denied','Unavailable','Cancelled',
                'Transport','MalformedReply','LostSession','ProcessExit','UnknownReason'];
const codes = ['content_filter','ETIMEDOUT','context_length_exceeded','rate_limit_exceeded',
               'EACCES','model_not_found','ABORT_ERR','ECONNRESET','invalid_response',
               'session_not_found','process_exit','unclassified'];
const totals = [
  [null,null,null,null,null], [11n,3n,0n,null,1n], [0n,3n,null,0n,null]
];
let checks = 0;
function eq(actual, expected, detail) {
  assert.deepEqual(actual,expected,detail);
  ++checks;
}
function reason(v) {
  assert.equal(v.type,'R');
  assert.equal(v.tag,1);
  assert.equal(v.bytes,undefined);
  if (v.fault === 7) {
    assert.ok(Number.isInteger(v.reason) && v.reason >= 0 && v.reason <= 4);
    return labels[v.reason + 7];
  }
  assert.ok(Number.isInteger(v.fault) && v.fault >= 0 && v.fault <= 6);
  assert.equal(v.reason,undefined);
  return labels[v.fault];
}
function safe(value) {
  eq(JSON.stringify(value, (_, v) => v instanceof Uint8Array ? decode.decode(v) :
    v instanceof Error ? v.message : typeof v === 'bigint' ? String(v) : v).includes(hidden),
     false, 'private material');
}
function begin(index, options = {}, limits = {}) {
  const d = descriptor(index,limits), site = fixture(index,options), events = [];
  const task = providerTurn(d,question,site,event => events.push(event));
  return {task, events, stats:site.stats};
}
async function run(index, options, limits) {
  const x = begin(index,options,limits);
  const result = await x.task.done;
  await x.task.closed;
  safe([result, ...x.events]);
  return {...x, result};
}
async function failure(index, label, options, limits) {
  const x = await run(index,options,limits);
  eq(reason(x.result),label,'provider '+index+' expected '+label);
  return x;
}

for (let i = 0; i < 3; ++i) {
  const {result, events, stats} = await run(i);
  eq([result.type,result.tag,decode.decode(result.bytes),result.counts],
     ['R',0,answer,totals[i]]);
  eq(events.map(e => e.tag === 2 ? [e.kind,e.phase] : [e.tag,decode.decode(e.bytes)]), [
    [[0,'水'],[0,0],[0,3],[0,'🚲']],
    [[1,'preview'],[2,0],[2,3],[1,'prior'],[1,answer]],
    [[0,'draft'],[1,0],[1,3]]
  ][i]);
  eq([stats.opened,stats.sent,stats.closed,stats.entered],[1,1,1,[question]]);
  if (i === 0) eq([stats.sessionClosed,stats.disconnect],[1,true]);
  if (i === 1) {
    eq(stats.thread, {workingDirectory:'/private/fixture', sandboxMode:'read-only',
      model:models[i], approvalPolicy:'never', webSearchMode:'disabled',
      skipGitRepoCheck:true, networkAccessEnabled:false});
    const config = stats.config.config;
    const provider = config.model_providers[config.model_provider];
    eq([provider.request_max_retries,provider.stream_max_retries,provider.supports_websockets],
       [0,0,false]);
    eq([config.features.shell_tool,config.features.apps,config.features.plugins,
        config.features.memories,config.features.unified_exec],[false,false,false,false,false]);
    eq(stats.config.codexPathOverride,'/private/launcher.mjs');
    eq(stats.config.env.PATH,undefined);
    eq(stats.config.env.NODE_OPTIONS,undefined);
    const write = await run(1,{mode:1},{mode:1});
    eq(write.stats.thread.sandboxMode,'workspace-write');
    eq(write.stats.config.config.sandbox_workspace_write,
       {exclude_tmpdir_env_var:true,exclude_slash_tmp:true,writable_roots:[],network_access:false});
  }
  if (i === 2) {
    eq(stats.off,1);
    eq([stats.session.tools,stats.session.noTools,stats.options.expandPromptTemplates],[[],'all',false]);
    eq([stats.settings.retry.enabled,stats.settings.retry.maxRetries,
        stats.settings.retry.provider.maxRetries,stats.settings.compaction.enabled,
        stats.settings.cacheWarming],[false,0,0,false,'off']);
    eq([stats.loader.noExtensions,stats.loader.noSkills,stats.loader.noContextFiles,
        stats.loader.noPromptTemplates,stats.loader.noThemes],[true,true,true,true,true]);
    eq([stats.runtime.allowModelNetwork,stats.runtime.modelsPath],[false,null]);
  }

  for (let j = 0; j < codes.length; ++j) {
    const thrown = Object.assign(new Error(hidden), {code:codes[j], stderr:hidden, token:hidden});
    const bad = await failure(i,labels[j],{thrown});
    eq(bad.stats.sent,1,'no retry after provider rejection');
    if (i !== 1) eq(bad.stats.closed,1,'close rejected session');
  }
  for (const [name,label] of [['AbortError','Cancelled'],['TimeoutError','TimedOut']]) {
    const bad = await failure(i,label,{thrown:new DOMException(hidden,name)});
    eq(bad.stats.sent,1,'DOMException '+name);
  }
  for (const bad of [{version:'0.0.1'}, {sdk:null}, {name:'@other/name'}])
    assert.throws(() => checkSite(descriptor(i),Object.assign(fixture(i),bad)),{code:'Unavailable'});
  for (const bad of [{retries:1}, {extraPrompts:1}, {retries:undefined}])
    assert.throws(() => checkSite(descriptor(i),Object.assign(fixture(i),bad)),{code:'UnaccountedWork'});
  for (const bad of [{mode:2}, {mode:1}, {model:'--config'}, {model:'test\n'}, {model:'a'.repeat(129)}])
    assert.throws(() => checkSite(descriptor(i,bad),fixture(i)),{code:'Denied'});
  for (const bad of [{sandbox:1},{sandbox:null},{root:'relative'}])
    assert.throws(() => checkSite(descriptor(i),Object.assign(fixture(i),bad)),{code:'Denied'});
  if (i === 2) {
    // A matching site sandbox must still not admit Pi WorkspaceWrite.
    assert.throws(() => checkSite(descriptor(i,{mode:1}),fixture(i,{mode:1})),{code:'Denied'});
    eq((await failure(i,'Denied',{mode:1},{mode:1})).stats.sent,0,'Pi refuses WorkspaceWrite');
  }

  const content = i === 0 ? delta : i === 1 ? x => message(x,'item.updated') : update;
  function complete(text) {
    if (i === 0) return [delta(text)];
    if (i === 1) return [message(text),completed({})];
    return end(assistant(text));
  }
  const overflow = await failure(i,'Over',{events:complete('éé')},{reply:3});
  eq(overflow.result.bytes,undefined);
  const long = await failure(i,'Over',{events:[content('🙂🙂x'),...complete('ok')]});
  eq(long.events,[],'no partial notice');
  const many = await failure(i,'Over',{events:[content(''),content('x'),...complete('a')]},{count:1});
  eq(many.events.length,1);
  const none = await failure(i,'Over',{events:[content(''),...complete('')]},{count:0});
  eq(none.events.length,0);
  const empty = await run(i,{events:complete('')},{reply:0,bytes:0});
  eq(empty.result.bytes.length,0);
  for (const s of ['\ud800','\udc00',new Uint8Array([0xc0,0xaf]),
                   new Uint8Array([0xf0,0x9f]),new Uint8Array([0xed,0xa0,0x80])]) {
    const malformed = await failure(i,'MalformedReply',{events:complete(s)});
    eq(malformed.events.length,0);
  }
  if (i !== 1) {
    const scalar = bytes('🚲');
    for (let n = 1; n < scalar.length; ++n) {
      const split = [content(scalar.slice(0,n)), content(scalar.slice(n))];
      if (i === 2) split.push(...complete('🚲'));
      const got = await run(i,{events:split},{count:1,bytes:4,reply:4});
      eq(decode.decode(got.result.bytes),'🚲');
      eq(got.events.map(x => decode.decode(x.bytes)),['🚲']);
    }
    await failure(i,'MalformedReply',
      {events:[content(scalar.slice(0,2)),...(i === 2 ? complete('final') : [])]});
  }
  let release, reject;
  const hold = new Promise((resolve, fail) => { release = resolve; reject = fail; });
  const race = begin(i,{events:[],block:() => hold},{turn:25, grace:5});
  eq(reason(await race.task.done),'TimedOut');
  race.task.cancel();
  await race.task.closed;
  eq(race.stats.cancel,1,'cancel once on timeout');
  reject(new Error(hidden));
  await sleep(2);
  eq(reason(await race.task.done),'TimedOut','first cause');
  const suspended = new Promise(resolve => { release = resolve; });
  const lost = begin(i,{events:[],block:() => suspended});
  await sleep(2);
  lost.task.cancel();
  lost.task.cancel();
  release();
  eq(reason(await lost.task.done),'Cancelled');
  await lost.task.closed;
  eq(lost.stats.cancel,1,'scoped cancellation');
  let late;
  const ended = await run(i,{late:fn => { late = fn; }});
  const before = ended.events.length;
  if (late) await late(content(hidden));
  eq(ended.events.length,before);
  eq(decode.decode((await ended.task.done).bytes),answer);
}

const disconnected = await run(0);
eq(disconnected.stats.closeOrder,[true,0],'close the session before the transport');
eq(disconnected.stats.order,['session/close','session/closed','client.close','transport.close'],
   'session close completes before the client and transport close');
for (const configOptions of [[null],{},1,[{category:'model',currentValue:models[0]},7]])
  await failure(0,'MalformedReply',{configOptions});
eq((await failure(0,'Denied',{configOptions:undefined})).stats.sent,0,'absent options are unverified');
// A zero cleanup grace still confirms cleanup that has already settled.
for (const i of [0,1,2]) {
  const zero = await run(i,{},{grace:0});
  eq([zero.result.tag,await zero.task.closed,zero.stats.forced],[0,true,0],'zero grace '+i);
}
const zeroStuck = await run(0,{closing:() => new Promise(() => {})},{grace:0});
eq([zeroStuck.result.tag,await zeroStuck.task.closed,zeroStuck.stats.forced],[0,false,1]);
const stuck = await run(0,{closing:() => new Promise(() => {})},{grace:5});
eq([stuck.result.tag,stuck.stats.forced],[0,1]);
eq(await stuck.task.closed,false,'forced close cannot certify isolation');
for (const close of [() => { throw new Error(hidden); }, () => Promise.reject(new Error(hidden))]) {
  const broken = await run(0,{close},{grace:50});
  eq([broken.result.tag,await broken.task.closed,broken.stats.forced],[0,false,1],
     'failed cleanup runs force callbacks');
}
eq(await disconnected.task.closed,true,'confirmed close');
let openSession;
const lateSession = begin(0,{opening:() => new Promise(r => { openSession = r; })});
await sleep(1);
lateSession.task.cancel();
eq(await lateSession.task.closed,false,'in-flight open cannot certify isolation');
openSession();
await sleep(2);
eq([lateSession.stats.sent,lateSession.stats.sessionClosed],[0,1],'late ACP session close');
let openCodex;
const earlyCodex = begin(1,{opening:() => new Promise(r => { openCodex = r; })},{grace:100});
await sleep(1);
let codexClosed = false;
earlyCodex.task.closed.then(() => { codexClosed = true; });
earlyCodex.task.cancel();
await sleep(5);
eq(codexClosed,false,'codex closed waits for pending runStreamed teardown');
openCodex();
eq(await earlyCodex.task.closed,false,'cancelled codex cannot certify isolation');
eq(earlyCodex.stats.returned,1,'iterator.return ran on late codex stream');
const early = await failure(1,'Over',{events:[message('payload too large')],
  close:() => new Promise(() => {})},{turn:75,grace:5});
eq(await early.task.closed,false,'iterator return stuck after first fault');
const implicit = await failure(2,'Denied',{implicit:true});
eq([implicit.stats.streams ?? 0,implicit.stats.sent],[0,0],'no model call during setup');
await failure(2,'MalformedReply',{events:end({...assistant(''),content:[null]})});
const disposed = await run(2);
eq(disposed.stats.closeOrder,[false,1],'unsubscribe before dispose');
eq(disposed.stats.order,['off','transport.close','runtime.dispose'],'Pi close order');
eq(disposed.stats.runtime.authPath,undefined);
const credentials = disposed.stats.runtime.credentials;
eq(await credentials.list(),[]);
eq(await credentials.read('openai'),undefined);
await assert.rejects(credentials.modify('openai'),{code:'Denied'});
await assert.rejects(credentials.delete('openai'),{code:'Denied'});
let resolveRuntime;
const lateRuntime = begin(2,{opening:() => new Promise(r => { resolveRuntime = r; })});
lateRuntime.task.cancel();
resolveRuntime();
await sleep(2);
eq([lateRuntime.stats.runtimeClosed,lateRuntime.stats.sent],[true,0]);
for (const requests of [[{},{}],[{context:{tools:[{}]}}],[{options:{maxRetries:1}}],
  [{model:{id:models[2],provider:'openai',api:'other'}}]]) {
  const stopped = await failure(2,'Denied',{requests});
  eq(stopped.stats.streams ?? 0,requests.length-1);
}
for (const [stop,label] of Object.entries({max_tokens:'Over',max_turn_requests:'Limited',
       refusal:'Refused',cancelled:'Cancelled',nonsense:'MalformedReply'}))
  await failure(0,label,{stop,events:[]});
for (const [code,label] of [[-32800,'Cancelled'],[-32002,'LostSession'],[-32000,'Denied']])
  await failure(0,label,{thrown:{code,message:hidden}});
await failure(0,'LostSession',{sessionId:'elsewhere'});
await failure(0,'MalformedReply',{events:[{sessionUpdate:'agent_message_chunk',content:{type:'image'}}]});
const permission = await failure(0,'Denied',{permission:true,events:[]});
eq(permission.stats.permission,{outcome:{outcome:'cancelled'}});
for (const policy of [null,{mode:1},{model:'other'},{extraPrompts:1},{root:'/elsewhere'},
                      {retries:1},{extensions:true}]) {
  const site = fixture(0);
  site.acpPolicy = policy && {...site.acpPolicy,...policy};
  assert.throws(() => checkSite(descriptor(0),site),{code:'Denied'});
  ++checks;
}
eq((await failure(0,'Denied',{model:'other'})).stats.sent,0);
for (const events of [[],[completed({})],[message('ok')],[{type:'item.completed'}],
     [message('ok'), completed({input_tokens:-1})], [message('ok'),completed({output_tokens:2**54})],
     [message('ok'),completed({output_tokens:0.5})], [message('ok'),completed('invalid')]])
  await failure(1,'MalformedReply',{events});
await failure(1,'LostSession',{events:[{type:'thread.started',thread_id:'other'}]});
await failure(1,'Denied',{events:[{type:'turn.started'}]});
await failure(1,'Limited',{events:[{type:'turn.failed',error:{status:429,message:hidden}}]});
await failure(1,'Transport',{events:[{type:'error',code:'ECONNRESET',message:hidden}]});
eq((await failure(1,'LostSession',{thread:'old'})).stats.sent,0);
const absent = (await run(1,{events:[message(''),completed({})]})).result.counts;
eq(absent,totals[0]);
const zeros = (await run(1,{events:[message(''),completed({cache_write_input_tokens:0})]})).result;
eq(zeros.counts,[null,null,null,0n,null]);
const absentFlag = (await run(1,{events:[message(''),
  {...completed({cache_write_input_tokens:0}),parleyCacheWriteAbsent:true}]})).result;
eq(absentFlag.counts,[null,null,null,null,null],'parleyCacheWriteAbsent preserves absence');
const presentFlag = (await run(1,{events:[message(''),
  {...completed({cache_write_input_tokens:0}),parleyCacheWriteAbsent:false}]})).result;
eq(presentFlag.counts,[null,null,null,0n,null],'parleyCacheWriteAbsent false keeps zero');
const stale = await run(1,{events:[message('yes'),completed({}),message(hidden)]});
eq(decode.decode(stale.result.bytes),'yes');
for (const options of [{retry:true},{retries:1},{extensions:[{}]},{tools:['bash']}])
  eq((await failure(2,'Denied',options)).stats.sent,0);
eq((await failure(2,'Unavailable',{noModel:true})).stats.sent,0);
for (const [stop,label] of Object.entries({aborted:'Cancelled',length:'Over',error:'UnknownReason',
       refusal:'Refused',other:'MalformedReply'}))
  await failure(2,label,{events:end(assistant('',stop))});
await failure(2,'Denied',{events:[{type:'auto_retry_start'}]});
await failure(2,'MalformedReply',{events:[]});
await failure(2,'MalformedReply',{events:end({role:'user',content:hidden})});
const prior = assistant('draft','toolUse',{input:9,output:2,cacheRead:1});
const final = assistant('final','stop',{input:1,output:3,cacheWrite:2});
const multi = await run(2,{events:[{type:'message_end',message:prior},
  {type:'turn_end',message:prior},...end(final)]});
eq(multi.result.counts,[10n,5n,null,null,null]);
eq(decode.decode(multi.result.bytes),'final');

async function frame(parts, limit) {
  const values = [];
  for await (const value of readFrames(parts,limit)) values.push(value);
  return values;
}
const data = bytes('{"text":"水🚲"}\r\n{"n":2}\n');
for (let i = 0; i <= data.length; ++i)
  eq(await frame([data.slice(0,i), data.slice(i)],128),[{text:answer},{n:2}]);
for (const bad of [bytes('{\n'),bytes('{}'),bytes('[]\n'),new Uint8Array([0xc0,0x80,10]),
                   new Uint8Array([0xf0,0x9f]), bytes('{"text":"\\ud800"}\n')])
  await assert.rejects(frame([bad],30),{code:'MalformedReply'});
await assert.rejects(frame([data],4),{code:'Over'});
async function* repeated(chunk, n) {
  for (let i = 0; i < n; ++i) yield chunk;
}
await assert.rejects(frame(repeated(bytes('{}\n'),8193)),{code:'Over'}); ++checks;
const bigLine = bytes('{"x":"'+'a'.repeat((1 << 19) - 10)+'"}\n');
await assert.rejects(frame(repeated(bigLine,34)),{code:'Over'}); ++checks;
await assert.rejects(frame(repeated(new Uint8Array(0),8193)),{code:'Over'}); ++checks;
console.log('S7 adapter checks',checks,'3 providers, 8 faults and 5 reasons each');
