/* Pure policy and wire tests. No executable, socket, credentials or SDK. */
import assert from 'node:assert/strict';
import { sandboxArgs, codexArgs, codexFrames, processPoint, encodePoint, remainingTime,
         featureArgs, verifyFeatures,
         acpCommand, acpTransport, providerTurn } from '../../runtime/runner.mjs';
import { descriptor, bytes, message, answer, completed, trace, hidden, fixture,
         question } from './fixtures.mjs';

let n = 0;
function eq(a,b) { assert.deepEqual(a,b); ++n; }
function rejects(fn,code) { assert.throws(fn,{code}); ++n; }
const root = '/private/space " (example)', file = '/private/trusted/bin/codex';
for (const mode of [0,1]) {
  const cmd = sandboxArgs(file,root,mode,['--version']);
  eq(cmd.slice(0,5),['-D','PROGRAM='+file,'-D','WORKSPACE='+root,'-p']);
  const rules = cmd[5];
  eq(rules.includes(root),false);
  eq(rules.includes(file),false);
  eq(rules.includes('(deny file-write*)'),true);
  eq(rules.includes('(deny process-fork)'),true);
  eq(rules.includes('(deny process-exec)'),true);
  eq(rules.includes('(allow process-exec (literal (param "PROGRAM")))'),true);
  eq(rules.includes('(deny network-inbound)'),true);
  eq(rules.includes('(deny network-bind)'),true);
  eq(rules.includes('(allow file-write* (subpath (param "WORKSPACE")))'),!!mode);
  eq(rules.includes('(deny file-write-mode (literal (param "WORKSPACE")))'),!!mode);
  eq(rules.includes('(deny file-write-unlink (literal (param "WORKSPACE")))'),!!mode);
  eq(cmd.slice(6),[file,'--version']);
  const d = descriptor(1,{mode});
  const sdk = codexArgs(d,root);
  eq(sdk.slice(0,2),['exec','--experimental-json']);
  for (const value of ['model_providers.parley.request_max_retries=0',
    'model_providers.parley.stream_max_retries=0','model_providers.parley.supports_websockets=false',
    'sandbox_workspace_write.exclude_slash_tmp=true','sandbox_workspace_write.writable_roots=[]',
    'sandbox_workspace_write.exclude_tmpdir_env_var=true','sandbox_workspace_write.network_access=false',
    'features.shell_tool=false','features.plugins=false','features.apps=false',
    'features.multi_agent=false','features.multi_agent_v2=false','features.unbounded_connection_retries=false',
    'features.hooks=false','features.image_generation=false','features.code_mode_host=false',
    'features.computer_use=false','features.browser_use=false','features.shell_snapshot=false',
    'features.daemon_auto_start=false','features.daemon_updates=false',
    'check_for_update_on_startup=false','features.skill_mcp_dependency_install=false',
    'web_search="disabled"','approval_policy="never"'])
    eq(sdk.includes(value),true);
  eq(sdk[sdk.indexOf('--cd')+1],root);
  eq(sdk[sdk.indexOf('--model')+1],d.model);
  eq(sdk[sdk.indexOf('--sandbox')+1],mode ? 'workspace-write' : 'read-only');
  for (const bad of ['--sandbox','--add-dir',' --help','a/b','a\n','a"','a\0','x'.repeat(129)])
    rejects(() => codexArgs({...d,model:bad},root),'Denied');
}
const config = featureArgs(descriptor(1),root);
eq(config.slice(-2),['features','list']);
eq(config.includes('--model'),false);
const report = config.filter(v => v.startsWith('features.')).map(v =>
  v.slice('features.'.length).replace('=false',' stable false')).join('\n');
eq(verifyFeatures(report),undefined);
const forced = report.replace('unified_exec stable false','unified_exec stable true')
  .replace('daemon_updates stable false','daemon_updates stable true');
rejects(() => verifyFeatures(forced),'Denied');
rejects(() => verifyFeatures(forced,'(allow default)'),'Denied');
for (const mode of [0,1]) {
  const profile = sandboxArgs(file,root,mode,[])[5];
  eq(verifyFeatures(forced,profile),undefined);
  for (const key of ['shell_tool','daemon_auto_start','unbounded_connection_retries']) {
    rejects(() => verifyFeatures(forced.replace(key+' stable false',key+' stable true'),profile),
      'Denied');
  }
}
for (const bad of ['',report.replace('unbounded_connection_retries stable false',
     'unbounded_connection_retries stable true'),report+'\nhooks stable false',
     report.replace('shell_tool stable false','shell_tool removed false'),
     report.replace('multi_agent_v2 stable false','')]) rejects(() => verifyFeatures(bad),'Denied');
rejects(() => sandboxArgs(file,root,2,[]),'Denied');
eq(remainingTime(170.9,50,100),50);
eq(remainingTime(170.9,500,100),70);
for (const cutoff of [99,100,100.99,NaN,Infinity,undefined])
  rejects(() => remainingTime(cutoff,500,100),'TimedOut');
const expired = fixture(0);
expired.cutoff = 1;
const timeout = providerTurn(descriptor(0),'anything',expired,() => assert.fail('late notice'));
eq(await timeout.done,{type:'R',tag:1,fault:1,reason:undefined});
eq(expired.stats.opened,0);
await timeout.closed;
eq(acpCommand(),['acp','--sandbox','--disable-telemetry','--include-default-customizations=false']);
for (const [data,code] of [[new Uint8Array([0xe2,10]),'MalformedReply'],
  [bytes('{"id":1}'),'MalformedReply'],[bytes('[]\n'),'MalformedReply'],
  [bytes('{}\n'),'ProcessExit'],[new Uint8Array((1<<20)+1),'Over']]) {
  const stream = {ndJsonStream(writer,reader) { return reader; }};
  const child = {stdin:{end() {}},stdout:[data]};
  let forced = 0;
  const t = acpTransport(stream,{child,exit:Promise.resolve(3),stop() { forced++; }});
  const reader = t.stream.getReader();
  while (!(await reader.read().catch(() => ({done:true}))).done) {}
  eq(await t.failure,code);
  t.force();
  eq(forced,1);
}
{
  const stream = {ndJsonStream(writer,reader) { return reader; }};
  const child = {stdin:{end() {}},stdout:[bytes('{}\n')]};
  const t = acpTransport(stream,{child,exit:Promise.resolve(0),stop() {},
    check() { throw new DOMException('timed out','TimeoutError'); }});
  const reader = t.stream.getReader();
  while (!(await reader.read().catch(() => ({done:true}))).done) {}
  eq(await t.failure,'TimedOut');
}
{
  // Valid < 1 MiB scientific-notation frame that JSON.stringify would expand past 1 MiB.
  const dense = bytes('{"a":['+Array(60000).fill('1e20').join(',')+']}\n');
  const stream = {ndJsonStream(writer,reader) { return reader; }};
  const child = {stdin:{end() {}},stdout:[dense]};
  const t = acpTransport(stream,{child,exit:Promise.resolve(0),stop() {}});
  const reader = t.stream.getReader();
  const first = await reader.read();
  eq(first.done,false);
  eq(first.value.length,dense.length);
  eq(first.value.length <= (1 << 20),true);
}
for (const [status,check,code] of [[1,() => {},'Denied'],[null,() => {},'Denied'],
  [0,() => { throw Object.assign(new Error('TimedOut'),{code:'TimedOut'}); },'TimedOut']]) {
  const stream = {ndJsonStream(writer,reader) { return reader; }};
  const child = {stdin:{end() {}},stdout:[]};
  const t = acpTransport(stream,{child,exit:Promise.resolve(status),stop() {},check});
  await assert.rejects(t.close(),{code}); ++n;
}
{
  const stream = {ndJsonStream(writer,reader) { return reader; }};
  const child = {stdin:{end() {}},stdout:[]};
  const t = acpTransport(stream,{child,exit:Promise.resolve(0),stop() {},check() {}});
  eq(await t.close(),undefined);
}

const start = [{type:'thread.started',thread_id:'s'},{type:'turn.started'}];
async function bridge(events,exit = 0) {
  const output = [];
  const raw = bytes(events.map(event => JSON.stringify(event)+'\n').join(''));
  await codexFrames([raw.slice(0,7),raw.slice(7)],Promise.resolve(exit),v => output.push(v));
  return output;
}
const filtered = await bridge([...start,...trace(1)]);
eq(JSON.stringify(filtered).includes(hidden),false);
eq(filtered.at(-1).parleyCacheWriteAbsent,true);
eq(filtered.at(-1).usage.cached_input_tokens,0);
eq(filtered.some(e => e.item?.type === 'reasoning'),false);
eq(filtered.some(e => e.item?.type === 'command_execution'),true);
const done = [...start,message(answer),{...completed({cache_write_input_tokens:0}),
              parleyCacheWriteAbsent:true}];
eq((await bridge(done)).at(-1).parleyCacheWriteAbsent,false);
for (const [events,exit,code] of [[done,2,'ProcessExit'],[done,null,'ProcessExit'],
  [[...done,...done],0,'MalformedReply'],[start,0,'MalformedReply'],
  [[...start,{type:'turn.failed',error:{code:429,message:hidden}}],1,'Limited'],
  [[...start,{type:'error',message:hidden}],0,'UnknownReason']]) {
  await assert.rejects(bridge(events,exit),{code}); ++n;
}
// A recorded process fault outranks the exit status and blocks success.
for (const [exit,code] of [[0,'Transport'],[null,'TimedOut'],[-2,'Unavailable']]) {
  const output = [];
  const raw = bytes(done.map(event => JSON.stringify(event)+'\n').join(''));
  await assert.rejects(codexFrames([raw],Promise.resolve(exit),v => output.push(v),
                                   () => { throw Object.assign(new Error(code),{code}); }),{code}); ++n;
  eq(output.some(v => v.type === 'turn.completed'),false);
}
const d = descriptor(2);
for (const point of [
  {type:'E',tag:0,bytes:bytes(answer)}, {type:'E',tag:1,bytes:bytes('')},
  {type:'E',tag:2,kind:2,phase:0},
  {type:'R',tag:0,bytes:bytes(answer),counts:[18446744073709551615n,0n,null,1n,null]},
  {type:'R',tag:1,fault:7,reason:3}, {type:'R',tag:1,fault:2,reason:undefined}
]) eq(processPoint(d,JSON.parse(JSON.stringify(encodePoint(point)))),point);
for (const frame of [{},{type:'E',tag:3},{type:'E',tag:2,kind:4,phase:1},
  {type:'E',tag:2,kind:2,phase:5},{type:'R',tag:1,fault:7,reason:5},
  {type:'R',tag:1,fault:3,reason:0},{type:'R',tag:1,fault:8},
  {type:'R',tag:0,text:'',counts:['00',null,null,null,null]},
  {type:'R',tag:0,text:'',counts:['18446744073709551616',null,null,null,null]},
  {type:'R',tag:0,text:'',counts:[]},{type:'E',tag:0,text:'\ud800'}])
  rejects(() => processPoint(d,frame),'MalformedReply');
rejects(() => processPoint(d,{type:'E',tag:0,text:'🚲🚲!'}),'Over');
for (const [fault,reason] of [[1,undefined],[7,1],[7,3],[7,4]]) {
  const failed = {type:'turn.failed',error:{parleyFault:fault,parleyReason:reason,message:hidden}};
  const t = providerTurn(descriptor(1),question,
    fixture(1,{events:[failed]}),() => assert.fail('unexpected event'));
  eq(await t.done,{type:'R',tag:1,fault,reason});
  await t.closed;
}
console.log('S7 host checks',n);
