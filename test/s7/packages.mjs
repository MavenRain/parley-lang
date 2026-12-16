/* Optional, offline verification against a trusted local SDK install.
   No agy, Codex CLI or model is contacted. Keep out of make check. */
import { installedProvider, providerTurn, openPiSession, acpTransport } from '../../runtime/runner.mjs';
import { PassThrough, Writable } from 'node:stream';
import { pins, question, answer, descriptor } from './fixtures.mjs';
import process from 'node:process';
import assert from 'node:assert/strict';
import { realpathSync, readdirSync } from 'node:fs';

const [root,home,peer] = process.argv.slice(2);
assert.equal(peer,realpathSync(new URL('./sdk-peer.mjs',import.meta.url)));
assert.equal(realpathSync(process.cwd()),home);
assert.deepEqual(readdirSync(home),[]);
// The same offline preconditions as pi-sdk.mjs, before any SDK loads.
assert.equal(process.env.PI_OFFLINE,'1');
assert.equal(process.env.HOME,home);
for (const key of ['OPENAI_API_KEY','CODEX_API_KEY']) assert.equal(process.env[key],undefined);
let bypass = 0;
globalThis.fetch = async () => { ++bypass; throw new Error('unrouted request'); };
let peerError;
const decode = new TextDecoder('utf-8',{fatal:true});
const encode = new TextEncoder();
const engine = typeof Deno !== 'undefined' ? Deno.version.deno : process.version;
for (const [provider,mode,cancel] of [[0,0,false],[0,0,true],[1,0],[1,1],[2,0]]) {
  const site = await installedProvider(provider,root);
  const d = descriptor(provider,{mode,turn:5000,grace:500});
  const sdk = site.sdk;
  assert.deepEqual([site.name,site.version],pins[provider]);
  Object.assign(site,{root:home,home,sandbox:mode,retries:0,extraPrompts:0});
  if (provider === 0) {
    const calls = [];
    let pending;
    const stdout = new PassThrough();
    const send = obj => {
      const bytes = encode.encode(JSON.stringify({jsonrpc:'2.0',...obj})+'\n');
      for (const byte of bytes) stdout.write(new Uint8Array([byte]));
    };
    const stdin = new Writable({write(chunk,encoding,next) {
      // A failed check here would only reject the SDK write and be
      // absorbed by cleanup. Record it and assert after the turn.
      try {
        const {method,id,params} = JSON.parse(decode.decode(chunk));
        if (method === 'initialize') {
          assert.equal(params.protocolVersion,1);
          assert.deepEqual(params.clientCapabilities,{});
          send({id,result:{protocolVersion:1,
            agentCapabilities:{sessionCapabilities:{close:{}}}}});
        } else if (method === 'session/new') {
          assert.deepEqual(params,{cwd:home,mcpServers:[]});
          send({id,result:{sessionId:'id',
            configOptions:[{id:'model',name:'Model',type:'select',category:'model',
              currentValue:d.model,options:[{value:d.model,name:'Fixture'}]}]}});
        } else if (method === 'session/prompt') {
          assert.equal(params.sessionId,'id');
          assert.deepEqual(params.prompt,[{type:'text',text:question}]);
          pending = id;
          send({method:'session/update',params:{sessionId:'id',update:{
            sessionUpdate:'agent_message_chunk',content:{type:'text',text:answer}}}});
          if (!cancel) send({id,result:{stopReason:'end_turn'}});
        } else if (method === 'session/cancel') assert.deepEqual(params,{sessionId:'id'});
        else if (method === '$/cancel_request') assert.deepEqual(params,{requestId:pending});
        else if (method === 'session/close') {
          assert.deepEqual(params,{sessionId:'id'});
          send({id,result:{}});
        } else assert.fail('unexpected method');
        calls.push(method);
      } catch (e) { peerError ??= e; }
      next();
    }});
    const exit = new Promise(resolve => {
      stdin.once('finish',() => { stdout.end(); resolve(0); });
    });
    site.connect = () => acpTransport(sdk,{child:{stdin,stdout},exit,stop() { stdout.end(); }});
    site.acpPolicy = {root:home,model:d.model,mode:0,retries:0,extraPrompts:0,extensions:false};
    const updates = [];
    const t = providerTurn(d,question,site,event => {
      updates.push(decode.decode(event.bytes));
      if (cancel) t.cancel();
    });
    const value = await t.done;
    // A cancelled turn cannot certify isolation. A completed one must.
    assert.equal(await t.closed,!cancel,'ACP cleanup confirmation');
    assert.equal(peerError,undefined,String(peerError?.stack));
    assert.deepEqual(updates,[answer]);
    const methods = ['initialize','session/new','session/prompt'];
    if (cancel) {
      assert.deepEqual([value.tag,value.fault,value.bytes],[1,6,undefined]);
      methods.push('session/cancel','$/cancel_request');
    } else {
      assert.equal(value.tag,0,JSON.stringify({calls,fault:value.fault,reason:value.reason}));
      assert.equal(decode.decode(value.bytes),answer);
    }
    assert.deepEqual(calls,[...methods,'session/close']);
    assert.equal(stdin.writableEnded,true);
  } else if (provider === 1) {
    site.path = peer;
    const t = providerTurn(d,mode ? question+'\nwritable' : question,site,() => {});
    const value = await t.done;
    assert.equal(await t.closed,true,'Codex cleanup confirmation');
    assert.equal(value.tag,0,JSON.stringify({fault:value.fault,reason:value.reason}));
    assert.equal(decode.decode(value.bytes),answer);
    assert.deepEqual(value.counts,[1n,null,null,null,null]);
  } else {
    const close = [];
    const io = {d:{...d,model:'gpt-5.4-mini'},alive() {},
      signal:new AbortController().signal,onClose:fn => close.push(fn)};
    try {
      await assert.rejects(openPiSession(io,site),{code:'Unavailable'});
      /* Construct the real session with a built-in catalog entry.
         Only the offline availability check is replaced. Never prompt. */
      const original = sdk.ModelRuntime;
      site.sdk = {...sdk,ModelRuntime:{async create(options) {
        const runtime = await original.create(options);
        const model = runtime.getModel('openai',io.d.model);
        assert.equal(model?.id,io.d.model);
        return new Proxy(runtime,{get(target,key) {
          if (key === 'getAvailableSnapshot') return () => [model];
          if (key === 'hasConfiguredAuth') return () => true;
          if (key === 'streamSimple') return () => assert.fail('model call');
          const val = target[key];
          return typeof val === 'function' ? val.bind(target) : val;
        }});
      }}};
      const session = await openPiSession(io,site);
      assert.deepEqual(session.getActiveToolNames(),[]);
      assert.deepEqual(session.messages,[]);
    } finally { for (const fn of close.reverse()) await fn(); }
  }
  assert.equal(bypass,0,'no unrouted fetch');
  assert.deepEqual(readdirSync(home),[],'no private files created');
  const name = cancel ? 'cancel' : mode ? 'WorkspaceWrite' : 'ReadOnly';
  console.log(engine,site.name,site.version,name,'offline SDK check passed, live prompts 0');
}
