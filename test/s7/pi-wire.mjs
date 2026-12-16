/* The injected request function only returns local Web streams. */
import { piFetch } from '../../runtime/runner.mjs';
import { descriptor, bytes, hidden, answer } from './fixtures.mjs';
import assert from 'node:assert/strict';

const endpoint = 'https://api.openai.com/v1/responses';
const d = descriptor(2);
let n = 0;
function eq(a,b) { assert.deepEqual(a,b); ++n; }
function record(type,extra = {}) { return 'event: '+type+'\r\ndata: '+JSON.stringify({type,...extra})+'\r\n\r\n'; }
const delta = record('response.output_text.delta',{delta:answer});
const complete = usage => record('response.completed',{response:{usage}});
const init = {method:'POST',body:JSON.stringify({model:d.model,stream:true,tools:[]})};
function peer(buf,status = 200,split = false,contentType = 'text/event-stream') {
  const state = {hits:0,why:[],cancelled:false,d,alive() {},signal:new AbortController().signal,
                 reject(code) { this.why.push(code); }};
  const stub = async (url,opts) => {
    eq(url,endpoint);
    eq(opts.redirect,'error');
    ++state.hits;
    const stream = new ReadableStream({start(ctrl) {
      if (split) for (const byte of buf) ctrl.enqueue(new Uint8Array([byte]));
      else ctrl.enqueue(buf);
      ctrl.close();
    }, cancel() { state.cancelled = true; }});
    return new Response(stream,{status,headers:{'Content-Type':contentType}});
  };
  const request = piFetch(state,stub);
  const read = async (url = endpoint,opts = init) => (await request(url,opts)).text();
  return {state,read};
}
for (const [usage,want] of [
  [undefined,[null,null,null,null,null]],
  [{input_tokens:0,output_tokens:0},[0n,0n,null,null,null]],
  [{input_tokens:11,input_tokens_details:{cached_tokens:3,cache_write_tokens:0},
    output_tokens:5,output_tokens_details:{reasoning_tokens:2}},[11n,5n,3n,0n,2n]]
]) {
  const body = delta+complete(usage);
  const {read,state} = peer(bytes(body),200,true);
  eq(await read(),body);
  eq(state.wireCounts,want);
  await assert.rejects(read(),{code:'Denied'});
  eq([state.hits,state.why],[1,['Denied']]);
}
for (const [url,options] of [['http://example.invalid',init],[endpoint,{...init,method:'GET'}],
    [endpoint,{...init,body:JSON.stringify({model:'other',stream:true})}],
    [endpoint,{...init,body:JSON.stringify({model:d.model,stream:false})}],
    [endpoint,{...init,body:JSON.stringify({model:d.model,stream:true,previous_response_id:'r'})}],
    [endpoint,{...init,body:JSON.stringify({model:d.model,stream:true,tools:[{type:'shell'}]})}]]) {
  const {read,state} = peer(bytes(''));
  await assert.rejects(read(url,options),{code:'Denied'});
  eq([state.hits,state.why],[0,['Denied']]);
}
{
  const {read,state} = peer(bytes('{}'),200,false,'application/json');
  await assert.rejects(read(),{code:'MalformedReply'});
  await new Promise(r => setTimeout(r,5));
  eq([state.hits,state.why,state.cancelled],[1,['MalformedReply'],true]);
}
for (const [err,code] of [[new TypeError('redirect'),'Transport'],
  [new DOMException(hidden,'AbortError'),'Cancelled'],
  [new DOMException(hidden,'TimeoutError'),'TimedOut']]) {
  const state = {hits:0,why:[],d,alive() {},signal:new AbortController().signal,
                 reject(c) { this.why.push(c); }};
  const request = piFetch(state,async () => { ++state.hits; throw err; });
  await assert.rejects(request(endpoint,init),{code});
  eq([state.hits,state.why],[1,[code]]);
}
for (const [input,code,status] of [
  [new Uint8Array([0xf0,0x9f]),'MalformedReply'],
  [new Uint8Array([0x80,10]),'MalformedReply'],[bytes(delta),'MalformedReply'],
  [bytes('data: {"x":"\\ud800"}\n\n'),'MalformedReply'],
  [bytes(complete({output_tokens:-1})),'MalformedReply'],
  [bytes(complete({})+complete({})),'MalformedReply'],
  [bytes(record('response.incomplete',{response:{incomplete_details:{reason:'max_output_tokens'}}})),'Over'],
  [bytes(record('response.refusal.delta',{delta:hidden})),'Refused'],
  [new Uint8Array((1<<20)+1),'Over'],[bytes(hidden),'Limited',429],
  [bytes(hidden),'Denied',403],[bytes(hidden),'Unavailable',503],
  // A bare CR would end an SSE line inside one LF-delimited frame.
  [bytes(':\rdata: {"type":"response.refusal.delta","delta":"x"}\r\r\n'+complete({})),'MalformedReply'],
  [bytes('event: x\rdata: {}\n\n'+complete({})),'MalformedReply'],
  [bytes(delta.replace('\r\n\r\n','\r\r\n')+complete({})),'MalformedReply']
]) {
  const {read,state} = peer(input,status);
  await assert.rejects(read(),{code});
  eq(state.why,[code]);
  eq(state.hits,1);
}
console.log('S7 Pi wire checks',n);
