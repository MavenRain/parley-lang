/* A private Pi peer deliberately keeps stale callbacks. Check dispatch,
   history and teardown independently of the generated Wasm counters. */
import assert from 'node:assert/strict';
import { prepareProviders, environment } from '../../runtime/runner.mjs';
import { fixture, bytes, assistant, end, update, sleep } from '../s7/fixtures.mjs';

export function peer(opts = {}) {
  const site = fixture(2,opts);
  const {stats} = site;
  const calls = [];
  site.sdk.createAgentSession = async config => {
    ++stats.opened;
    await opts.open?.();
    let current, stale, running = false;
    const session = {
      messages:[], model:config.model, autoRetryEnabled:false, autoCompactionEnabled:false,
      isIdle:true,systemPrompt:'Answer the given prompt. No tools.',
      getActiveToolNames:() => [],
      subscribe(fn) {
        assert.equal(current,undefined);
        current = fn;
        return () => {
          ++stats.off;
          stale = current;
          current = undefined;
          return opts.off?.();
        };
      },
      async prompt(prompt,options) {
        assert.equal(running,false,'serial session');
        assert.equal(options.expandPromptTemplates,false);
        running = true;
        try {
          const n = ++stats.sent;
          calls.push(prompt);
          stats.history ??= [];
          stats.history.push(session.messages.filter(m => m.role !== 'system').map(m => m.content[0].text));
          if (opts.system && n === 1)
            session.messages.push({role:'system',content:'',sections:{base:session.systemPrompt}});
          session.messages.push({role:'user',content:[{type:'text',text:prompt}]});
          const request = () => config.modelRuntime.streamSimple(config.model,
            {messages:opts.context?.(n,session.messages) ?? session.messages,tools:[]},{maxRetries:0});
          request();
          const callback = current;
          stale?.(update('leak'));
          for (const e of end(assistant('old'))) stale?.(e);
          const value = await opts.answer?.(n,{session,callback,request,stats,
            publish:event => current?.(event)}) ??
            (n === 1 ? 'B' : '水🚲');
          if (n === 1) callback(update('first'));
          if (n === 2 && !opts.quiet) {
            const split = bytes('水🚲');
            callback(update(split.subarray(0,2)));
            callback(update(split.subarray(2,5)));
            callback(update(split.subarray(5)));
          }
          const final = assistant(value,'stop',n === 1 ? {input:1,output:5} :
            {input:3,output:2,cacheRead:0});
          session.messages.push(final);
          for (const e of end(final)) callback(e);
          opts.after?.(n,session);
        } finally { running = false; }
      },
      abort() { ++stats.cancel; return opts.abort?.(); },
      dispose() { ++stats.closed; return opts.dispose?.(); }
    };
    return {session};
  };
  return {site,calls,stats};
}

export async function sessions(compile) {
  let checks = 0;
  function eq(a,b) { assert.deepEqual(a,b); ++checks; }
  const images = new Map();
  for (const name of ['liveShape','usageShape','stopShape','logShape','twoShapes','raceShapes',
                      'laterShape','unsupportedTail','expiryShape','codexDialog','acpDialog',
                      'writeDialog']) images.set(name,await compile(name));
  async function prepare(name,peers,cap = 4,caps = environment()) {
    let next = 0;
    return prepareProviders(images.get(name),[],cap,() => peers[next++].site,caps);
  }
  for (const name of ['unsupportedTail','acpDialog','codexDialog','writeDialog']) {
    let resolved = 0;
    await assert.rejects(prepareProviders(images.get(name),[],4,d => {
      ++resolved;
      return fixture(d.provider);
    }),{code:'Denied'});
    eq(resolved,0);
  }
  const vacant = peer();
  await assert.rejects(prepare('liveShape',[vacant],1),{code:'UnaccountedWork'});
  await assert.rejects(prepare('liveShape',[vacant],2,{...environment(),storage:1}),{code:'NoCapacity'});
  eq([vacant.stats.opened,vacant.stats.sent],[0,0]);
  async function perform(name,peers,output,status = 0) {
    const job = await prepare(name,peers);
    for (const p of peers) eq([p.stats.opened,p.stats.sent],[0,0]);
    const result = await job.run();
    eq([result.output,result.status],[output,status]);
    eq([job.opened,job.closed,job.live],[peers.length,peers.length,0]);
    eq(job.slots.every(s => !s.lease),true);
    eq(job.providers.running.size,0);
    eq(job.providers.retiring.size,0);
    return result;
  }
  const p = peer();
  const normal = await perform('liveShape',[p],'水🚲');
  eq([normal.started,normal.terminals,normal.preview],[2,2,'水🚲']);
  eq([p.stats.opened,p.stats.closed,p.stats.off,p.stats.streams,p.stats.runtimeClosed],
     [1,1,2,2,true]);
  eq(p.calls,['A','B']);
  eq(p.stats.history,[[],['A','B']]);
  await perform('usageShape',[peer()],'cached');
  await perform('logShape',[peer({quiet:true})],'quiet');
  await perform('logShape',[peer()],'🚲');
  const early = peer();
  await perform('stopShape',[early],'B');
  eq([early.calls,early.stats.closed],[['A'],1]);
  const left = peer({answer:async n => { if (n === 1) await sleep(10); return n === 1 ? 'L' : 'left'; }});
  const right = peer({answer:n => n === 1 ? 'R' : 'right'});
  const joint = await perform('twoShapes',[left,right],'right');
  eq(joint.started,4);
  eq([left.calls,right.calls],[['A','L'],['A','R']]);
  eq([left.stats.history,right.stats.history],[[[],['A','L']],[[],['A','R']]]);
  eq([left.stats.closed,right.stats.closed],[1,1]);
  const first = peer(), second = peer();
  await perform('laterShape',[first,second],'水🚲');
  eq([first.stats.history[0],second.stats.history[0]],[[],[]]);

  for (const [err,want] of [['session_not_found','LostSession'],['content_filter','Refused'],
                             ['ABORT_ERR','Cancelled'],[429,'Limited']]) {
    for (const turn of [1,2]) {
      const q = peer({answer:n => { if (turn === n) throw {code:err,status:err}; }});
      await perform('liveShape',[q],want,1);
      eq([q.stats.sent,q.stats.closed],[turn,1]);
    }
  }
  const large = peer({answer:n => n === 2 ? 'x'.repeat(17) : 'B'});
  await perform('liveShape',[large],'Over',1);
  const corrupt = peer({after:(n,s) => { if (n === 1) s.messages.length = 0; }});
  await perform('liveShape',[corrupt],'LostSession',1);
  eq([corrupt.stats.opened,corrupt.stats.sent],[1,1]);
  await perform('liveShape',[peer({system:true})],'水🚲');
  const clone = peer({system:true,context:(_n,xs) => structuredClone(xs)});
  await perform('liveShape',[clone],'水🚲');
  eq(clone.stats.streams,2);
  const forged = peer({system:true,context:(n,xs) => {
    const sent = structuredClone(xs);
    if (n === 2) sent[0].sections.base = 'foreign';
    return sent;
  }});
  await perform('liveShape',[forged],'LostSession',1);
  eq(forged.stats.streams,1);
  const changed = peer({system:true,answer:(n,{session}) => {
    if (n === 2) session.messages[0].sections.base = 'changed';
  }});
  await perform('liveShape',[changed],'LostSession',1);
  const active = peer({after:(n,s) => { if (n === 1) s.isIdle = false; }});
  await perform('liveShape',[active],'Denied',1);
  eq(active.stats.sent,1);
  const mutated = peer({after:(n,s) => { if (n === 1) s.messages[0].content[0].text = 'x'; }});
  await perform('liveShape',[mutated],'LostSession',1);
  eq(mutated.stats.sent,1);
  const unsafe = peer({after:(n,s) => { if (n === 1) s.autoRetryEnabled = true; }});
  await perform('liveShape',[unsafe],'Denied',1);
  eq(unsafe.stats.sent,1);
  const doubled = peer({answer:(n,{request}) => { if (n === 2) request(); }});
  await perform('liveShape',[doubled],'Denied',1);
  eq(doubled.stats.streams,2);
  let unlock, old;
  const gate = new Promise(resolve => { unlock = resolve; });
  const stale = peer({answer:async (n,{request}) => {
    if (n === 1) old = gate.then(request).then(() => 'sent',e => e.code);
    else {
      unlock();
      eq(await old,'Denied');
    }
  }});
  await perform('liveShape',[stale],'水🚲');
  eq(stale.stats.streams,2);

  // Route a stale emission through the *new* listener, as an SDK event
  // bus might. The callback itself belongs to the current generation.
  let unblock, publication;
  const suspended = new Promise(resolve => { unblock = resolve; });
  const bus = peer({quiet:true,answer:async (n,{publish}) => {
    if (n === 1) publication = suspended.then(() => publish(update('stale')));
    else {
      unblock();
      await publication;
    }
  }});
  async function inspect(name,peers) {
    const job = await prepare(name,peers);
    const {output,status} = await job.run();
    eq([job.live,job.opened,job.closed,job.providers.retiring.size],[0,peers.length,peers.length,0]);
    return [output,status];
  }
  const staleView = await inspect('logShape',[bus]);
  // A provider must not give the same object to two in-flight owners.
  let give;
  const shared = new Promise(resolve => { give = resolve; });
  const holder = peer({answer:(n,{session}) => { if (n === 1) give({session}); }});
  const alias = peer();
  alias.site.sdk.createAgentSession = () => shared;
  const duplicate = await inspect('twoShapes',[holder,alias]);
  // A peer's local log can be correct while it submits a different
  // prompt history to the model. Check before the second dispatch.
  const dropped = peer({context:(n,xs) => n === 1 ? xs : xs.slice(-1)});
  const foreign = peer({context:(n,xs) => n === 1 ? xs : [xs[0],assistant('foreign'),xs[2]]});
  const missing = await inspect('liveShape',[dropped]);
  const exchanged = await inspect('liveShape',[foreign]);
  eq([staleView,duplicate,holder.stats.closed,holder.stats.streams,
      missing,dropped.stats.streams,exchanged,foreign.stats.streams],
     [['quiet',0],['Denied',1],1,2,['LostSession',1],1,['LostSession',1],1]);

  const detach = peer({off:() => Promise.reject(new Error('private'))});
  await perform('liveShape',[detach],'LostSession',1);
  eq([detach.stats.sent,detach.stats.closed],[1,1]);
  const slow = peer({answer:async n => { if (n === 2) await new Promise(() => {}); }});
  await perform('expiryShape',[slow],'TimedOut',1);
  eq([slow.stats.cancel,slow.stats.closed],[1,1]);
  const stalled = peer({dispose:() => new Promise(() => {})});
  await perform('liveShape',[stalled],'水🚲');
  eq([stalled.stats.closed,stalled.stats.runtimeClosed],[1,true]);

  // Advance the measured clock during settlement without real sleeps.
  async function chargeClose(elapsed) {
    const job = await prepare('liveShape',[peer()]);
    const settle = job.providers.settle.bind(job.providers);
    let at;
    job.providers.settle = async () => {
      await settle();
      at = Math.ceil(performance.now()-job.epoch);
      job.epoch -= elapsed;
    };
    const observed = await job.run().then(r => r.charged >= at+elapsed,e => e.code);
    eq([job.opened,job.closed,job.live,job.providers.retiring.size],[1,1,0,0]);
    return observed;
  }
  eq([await chargeClose(17),await chargeClose(images.get('liveShape').manifest.w)],
     [true,'Expired']);

  let release;
  const waiting = new Promise(resolve => { release = resolve; });
  const delayed = peer({open:() => waiting});
  const race = await perform('raceShapes',[peer(),delayed],'水🚲');
  eq([race.started,race.cancelled,delayed.stats.sent],[3,1,0]);
  release();
  await sleep(0);
  eq([delayed.stats.sent,delayed.stats.closed,delayed.stats.runtimeClosed],[0,1,true]);
  let late;
  const pending = new Promise((_,reject) => { late = reject; });
  const loser = peer({answer:() => pending,abort:() => Promise.reject(new Error('aborted'))});
  await perform('raceShapes',[loser,peer()],'水🚲');
  late(new Error('late rejection'));
  await sleep(0);
  eq([loser.stats.cancel,loser.stats.closed,loser.stats.sent],[1,1,1]);

  const broken = peer();
  const host = await prepare('liveShape',[broken]);
  const read = host.read.bind(host);
  host.read = (...args) => {
    const kind = read(...args);
    if (kind === 2) throw new Error('host');
    return kind;
  };
  await assert.rejects(host.run(),{code:'AdapterFailure'});
  eq([broken.stats.sent,broken.stats.closed,host.live,host.opened,host.closed],[1,1,0,1,1]);
  console.log('S8 provider sessions: '+images.size+' images, '+checks+' checks, zero live prompts');
}
