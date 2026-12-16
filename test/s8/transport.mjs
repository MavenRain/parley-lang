/* Exercise the exact child protocol over private, offline pipes. */
import assert from 'node:assert/strict';
import { PassThrough } from 'node:stream';
import { piLink, piDialogChild, readFrames, checkSite, piFetch } from '../../runtime/runner.mjs';
import { descriptor, bytes } from '../s7/fixtures.mjs';
import { peer } from './sessions.mjs';

const d = descriptor(2,{fuel:3});
const frame = x => bytes(JSON.stringify(x)+'\n');
const begin = generation => ({type:'begin',generation,remaining:d.turn});
const input = (generation,prompt) => ({type:'prompt',generation,prompt,remaining:d.turn});
const ready = generation => ({type:'ready',generation});
const answer = generation =>
  ({generation,type:'R',tag:0,text:'B',counts:[null,null,null,null,null]});
let checks = 0;
function eq(a,b) { assert.deepEqual(a,b); ++checks; }
function pipes(run) {
  const stdin = new PassThrough(), stdout = new PassThrough();
  const send = async point => {
    const data = frame(point);
    for (const octet of data) stdout.write(Uint8Array.of(octet));
  };
  const exit = Promise.resolve().then(() => run(stdin,send)).then(ok => ok ? 0 : 1,() => 1)
    .finally(() => stdout.end());
  const p = {child:{stdin,stdout},exit,check() {},detachStdout() {},
    forceKill() { stdin.end(); stdout.end(); }};
  return piLink(d,p);
}
async function ask(link,prompt) {
  const trace = [];
  let started = false, terminal;
  await link.turn({d,prompt,until:performance.timeOrigin+performance.now()+d.turn,alive() {},onCancel() {},
    start() { eq(started,false); started = true; },
    notice(v) { eq(started,true); trace.push(new TextDecoder().decode(v.bytes)); },
    reply(v,counts) { eq(started,true); terminal = [new TextDecoder().decode(v),counts]; }});
  return {trace,terminal};
}
const p = peer();
const link = pipes((stream,send) => piDialogChild(d,p.site,stream,send));
const one = await ask(link,'水🚲\n\u0000');
eq(one.trace,['first']);
eq(one.terminal,['B',[1n,5n,null,null,null]]);
const two = await ask(link,'B');
eq(two.trace,['水','🚲']);
eq(two.terminal,['水🚲',[3n,2n,0n,null,null]]);
await link.close();
eq([p.calls,p.stats.opened,p.stats.closed,p.stats.streams],[['水🚲\n\u0000','B'],1,1,2]);
await assert.rejects(ask(link,'again'),{code:'LostSession'});

// The child anchors durations to its own clock. A fault before the
// readiness signal must retain its code and suppress the next prompt.
const incoming = [];
const handshake = pipes(async (stream,send) => {
  for await (const r of readFrames(stream)) {
    incoming.push([r.type,r.generation,!Object.hasOwn(r,'until') &&
      Number.isSafeInteger(r.remaining) && r.remaining > 0 && r.remaining <= d.turn]);
    if (r.generation === 2) {
      await send({type:'R',tag:1,fault:7,reason:2,generation:2});
      return false;
    }
    await send(r.type === 'begin' ? ready(1) : answer(1));
  }
});
await ask(handshake,'A');
const failure = await ask(handshake,'B').then(() => 'sent',e => e.code);
eq([failure,incoming],['LostSession',[['begin',1,true],['prompt',1,true],['begin',2,true]]]);
const denied = pipes(async (_stream,send) => {
  await send({type:'R',tag:1,fault:4,generation:1});
  return false;
});
await assert.rejects(ask(denied,'x'),{code:'Denied'});

const error = peer({answer:n => { if (n === 2) throw {code:'content_filter'}; }});
const broken = pipes((stream,send) => piDialogChild(d,error.site,stream,send));
await ask(broken,'A');
await assert.rejects(ask(broken,'B'),{code:'Refused'});
broken.stop();
eq(error.calls,['A','B']);
for (const bad of [[begin(2)],[begin(1),input(2,'bad')],[begin(1),input(1,'x'.repeat(65537))],
                   [{type:'begin',generation:1,until:0}],[{...begin(1),remaining:0}],
                   [{...begin(1),remaining:d.turn+1}],[{...begin(1),remaining:1.5}],
                   [begin(1),{...input(1,'no'),remaining:0}],
                   [begin(1),{...input(1,'no'),remaining:d.turn+1}],
                   [input(1,'wrong')],[begin(1),{type:'eof'}]]) {
  const q = peer();
  await assert.rejects(piDialogChild(d,q.site,bad.map(frame),async () => {}));
  eq(q.stats.sent,0);
}
const cap = peer();
const messages = [];
const requests = [1,2,3,4].flatMap(g => [begin(g),input(g,'A')]);
await piDialogChild(d,cap.site,requests.map(frame),async p => messages.push(p));
eq([cap.stats.sent,cap.stats.opened,cap.stats.closed],[3,1,1]);
eq(messages.filter(m => m.type === 'R').map(m => m.generation),[1,2,3]);

for (const extra of [null,answer(1),ready(1),{generation:1,type:'E',tag:0,text:'late'},
                     {generation:1,type:'R',tag:1,fault:4}]) {
  const seen = [];
  const stale = pipes(async (stream,send) => {
    for await (const r of readFrames(stream)) {
      if (r.type === 'begin') {
        if (r.generation === 2) {
          if (extra) await send(extra);
          return false;
        }
        await send(ready(1));
      } else {
        seen.push(r.prompt);
        await send(answer(1));
      }
    }
  });
  await ask(stale,'A');
  await assert.rejects(ask(stale,'B'),{code:extra ? 'MalformedReply' : 'LostSession'});
  stale.stop();
  eq(seen,['A']);
}
const refused = descriptor(2,{fuel:64,bytes:65536,count:450});
assert.throws(() => checkSite(refused,peer().site),{code:'NoCapacity'});
// The final HTTP request must preserve the same private conversation
// after the SDK converts its context to the Responses schema.
const control = {role:'developer',content:'Answer the given prompt. No tools.'};
const first = {role:'user',content:[{type:'input_text',text:'A'}]};
const prior = {role:'assistant',type:'message',status:'completed',id:'m',
  content:[{type:'output_text',text:'B',annotations:[]}]};
const current = {role:'user',content:[{type:'input_text',text:'水🚲'}]};
const body = {model:d.model,stream:true,store:false,input:[control,first,prior,current]};
async function sendWire(change) {
  const state = {d,prompt:'水🚲',alive() {},reject() {},signal:new AbortController().signal};
  const owner = {current:state,history:['A','B'],session:{systemPrompt:control.content}};
  let sent = 0;
  const send = piFetch(state,async () => {
    ++sent;
    return new Response('private',{status:429});
  },owner);
  const error = await send('https://api.openai.com/v1/responses',
    {method:'POST',body:JSON.stringify({...body,...change})}).then(() => 'ok',e => e.code);
  return [sent,error];
}
eq(await sendWire({}),[1,'Limited']);
for (const xs of [[control,current],[control,first,prior,first],
                  [control,current,prior,first],[control,first,{...prior,type:'item_reference'},current],
                  [{...control,content:'changed'},first,prior,current],
                  [control,first,{...prior,content:[{type:'output_text',text:'other'}]},current],
                  [control,first,prior,{...current,content:[{type:'input_image',text:'水🚲'}]}]])
  eq(await sendWire({input:xs}),[0,'LostSession']);
for (const change of [{store:true},{conversation:'old'},{instructions:'other'},
                      {prompt:{id:'other'}},{background:true}])
  eq(await sendWire(change),[0,'Denied']);
console.log('S8 Pi serial pipe: '+checks+' checks, zero live prompts');
