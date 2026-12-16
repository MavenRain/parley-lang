/* Optional installed Pi integration test. Run with a clean environment
   inside a no-network, no-write sandbox. All responses are local. */
import assert from 'node:assert/strict';
import { readdirSync, realpathSync } from 'node:fs';
import process from 'node:process';
import { installedProvider, providerTurn } from '../../runtime/runner.mjs';
import { descriptor, answer, question } from './fixtures.mjs';

const [root,home] = process.argv.slice(2);
assert.equal(process.env.PI_OFFLINE,'1');
assert.equal(process.env.OPENAI_API_KEY,undefined);
assert.equal(process.env.HOME,home);
assert.equal(realpathSync(process.cwd()),home);
assert.deepEqual(readdirSync(home),[]);
let bypass = 0;
globalThis.fetch = async () => { ++bypass; throw new Error('unrouted request'); };
process.env.OPENAI_API_KEY = 'inert-fixture';
const site = await installedProvider(2,root);
const decode = new TextDecoder('utf-8',{fatal:true});
const d = descriptor(2,{model:'gpt-5.4-mini',turn:10000,grace:1000});
const item = {type:'message',id:'m',role:'assistant',status:'completed',content:[
  {type:'output_text',text:answer,annotations:[]}]};
const response = {id:'test',status:'completed',model:d.model,output:[item],
  usage:{input_tokens:11,input_tokens_details:{cached_tokens:3},output_tokens:4,
         output_tokens_details:{reasoning_tokens:0},total_tokens:15}};
const events = [
  {type:'response.created',response:{id:'test',status:'in_progress',output:[]}},
  {type:'response.output_item.added',output_index:0,
   item:{...item,status:'in_progress',content:[]}},
  {type:'response.output_text.delta',item_id:'m',output_index:0,content_index:0,delta:answer},
  {type:'response.output_item.done',output_index:0,item},
  {type:'response.completed',response}
];
let requests = 0;
Object.assign(site,{home,root:home,sandbox:0,retries:0,extraPrompts:0,
  async request(url,opts) {
    ++requests;
    assert.equal(url,'https://api.openai.com/v1/responses');
    assert.equal(opts.redirect,'error');
    const body = JSON.parse(opts.body);
    assert.equal(body.model,d.model);
    assert.equal(body.tools?.length ?? 0,0);
    assert.ok(opts.body.includes(JSON.stringify(question)));
    if (requests === 2) return new Response('private',{status:429});
    return new Response(events.map(event => 'data: '+JSON.stringify(event)+'\n\n').join(''),
                        {headers:{'content-type':'text/event-stream'}});
  }
});
const notices = [];
const t = providerTurn(d,question,site,v => notices.push(v));
const result = await t.done;
assert.equal(await t.closed,true,'confirmed Pi cleanup');
assert.equal(result.tag,0,JSON.stringify({fault:result.fault,reason:result.reason,requests,bypass}));
assert.equal(decode.decode(result.bytes),answer);
assert.deepEqual(notices.map(e => decode.decode(e.bytes)),[answer]);
assert.deepEqual(result.counts,[11n,4n,3n,null,0n]);
const limited = providerTurn(d,question,site,() => assert.fail('unexpected notice'));
assert.deepEqual(await limited.done,{type:'R',tag:1,fault:3,reason:undefined});
await limited.closed;
assert.deepEqual([requests,bypass],[2,0]);
assert.deepEqual(readdirSync(home),[]);
console.log('Pi installed SDK with local SSE and 429, requests intercepted 2, live prompts 0');
