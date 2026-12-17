/* JavaScript control slices for the four originals. See docs/PORTS.md
   for line ranges and the data projection. No compiler or runner imports.
   All agent calls below resolve from a private virtual clock. */
import assert from 'node:assert/strict';
import { setImmediate } from 'node:timers/promises';

const parallel = thunks => Promise.all(thunks.map(run => run()));
const pipeline = (xs, scout, verify) =>
  parallel(xs.map(x => async () => verify(await scout(x),x)));
class Failure extends Error {}
const stop = code => { throw new Failure(code); };

function originalAudit(agent) {
  // audit-rule-verify.js, 145-152. Only the reviewer has a second tier.
  async function review(number) {
    const q = 'audit'+number;
    let result;
    try { result = await agent('primary',q); }
    catch (e) { if (!(e instanceof Failure) || e.message !== 'Transport') throw e; }
    if (result == null) result = await agent('reserve',q);
    if (result == null) return null;
    assert.ok(['good','revise'].includes(result));
    return {number,disposition:result === 'good' ? 'ready' : 'needs-work'};
  }
  return async () => {
    const discovery = await agent('clerk','discover');
    if (!discovery) return 'empty';
    assert.ok(['joined','apart'].includes(discovery));
    const items = ['A','B'];
    const clusters = discovery === 'joined' ? [items] : items.map(i => [i]);

    // 188-214. Match cluster members by number, ignoring null audit results.
    const audits = (await parallel(items.map(pr => () => review(pr)))).filter(Boolean);
    const byNumber = {};
    audits.forEach(a => { byNumber[a.number] = a; });
    const contested = clusters.filter(members => members.length > 1);
    const rulings = (await parallel(contested.map(members => async () => {
      const present = members.map(n => byNumber[n]).filter(Boolean);
      if (present.length < 2) return null;
      const order = present.map(a => a.disposition).join(',');
      const prompt = {'ready,needs-work':'ruleAB','needs-work,ready':'ruleBA',
        'ready,ready':'ruleAA','needs-work,needs-work':'ruleBB'}[order];
      const winner = await agent('clerk',prompt);
      if (winner == null) return null;
      assert.ok(['awardA','awardB'].includes(winner));
      return {superseded:members.filter(n => 'award'+n !== winner)};
    }))).filter(Boolean);
    const superseded = new Set(rulings.flatMap(r => r.superseded));

    // 215-238. Only the member superseded by the ruling is consequential here.
    const toVerify = audits.filter(a =>
      ['superseded','stale','uncertain'].includes(a.disposition) || superseded.has(a.number));
    if (!toVerify.length) return contested.length && audits.length === 2 ? 'unruled' : 'unopposed';
    assert.equal(toVerify.length,1);
    const [disposition] = await parallel(toVerify.map(a => async () => {
      const v = await agent('clerk','verify'+a.number);
      const correction = v === 'corrected' ? 'ready' : null;
      return a.number+'-'+(correction ?? (superseded.has(a.number) ? 'superseded' : a.disposition));
    }));
    return disposition;
  };
}

// orbgrand-round.js, 97-102 and 231-252. The candidate name is the section ID.
async function originalSections(agent,sections) {
  const tryAgent = (prompt,role,tries = 3) =>
    agent(role,prompt).then(r => (r || tries <= 1) ? r : tryAgent(prompt,role,tries-1));
  const results = await pipeline(sections,
    sec => tryAgent('p'+sec,'scout'),
    (candidate,sec) => {
      if (!candidate) return null;
      if (candidate !== 'c'+sec) stop('Malformed');
      return tryAgent('p'+sec,'verify').then(v => {
        if (!v) return null;
        if (v !== 'ship' && v !== 'hold') stop('Malformed');
        return {file:sec,ship:v === 'ship'};
      });
    });
  const clean = results.filter(Boolean);
  return {shipped:clean.filter(r => r.ship).map(r => r.file),
    held:clean.filter(r => !r.ship).map(r => r.file)};
}

// topcoat-oracle-m24-build.js, 243-261. The build input is fixed.
async function originalPanel(agent) {
  const panel = await parallel([
    () => agent('a','checkA'), () => agent('b','checkB'), () => agent('c','checkC'),
  ]);
  if (!panel[0] && !panel[1]) stop('blocked-verify');
  const key = panel.map(value =>
    ({gateOK:'A',finding:'B',dispute:'C'})[value] ?? '_').join('');
  const q = {ABC:'full',_BC:'noA',A_C:'noB',AB_:'noC',A__:'onlyA',_B_:'onlyB'}[key];
  const adj = await agent('judge',q);
  if (!adj) stop('blocked-judge');
  assert.ok(['accept','decline'].includes(adj));
  return adj === 'accept' ? 'fix' : 'reject';
}

// ctxcat-review.js, 1042-1058, 1188-1230 and 1242-1300.
// The resolved shard hits are pinned. There are no deterministic tripwires.
async function originalContext(agent,observations) {
  const sets = await parallel([() => agent('finder','left'),() => agent('finder','right')]);
  const catalog = {
    lowKey:{file:'a',lines:'7',severity:'medium',title:'left'},
    highKey:{file:'a',lines:'7',severity:'high',title:'right'},
    otherKey:{file:'b',lines:'7',severity:'high',title:'right'},
  };
  const raw = sets.filter(Boolean).map(name => ({...catalog[name],detail:''}));
  const rank = s => ['critical','high','medium','low','nit'].indexOf(s);
  const byKey = new Map();
  raw.forEach(f => {
    const key = f.file+':'+parseInt(f.lines,10);
    const prev = byKey.get(key);
    if (!prev) { byKey.set(key,f); return; }
    const keep = rank(f.severity) < rank(prev.severity) ? f : prev;
    const drop = keep === f ? prev : f;
    if (drop.title && drop.title !== keep.title) keep.detail += ' (also flagged: '+drop.title+')';
    byKey.set(key,keep);
  });
  const findings = [...byKey.values()].map((f,id) => ({id,...f}));
  observations.keys = findings.length;
  if (!findings.length) return '0';
  const [first] = findings;
  if (first.detail) {
    assert.equal(first.severity,'high');
    assert.equal(first.title,'right');
    assert.equal(first.detail,' (also flagged: left)');
  }
  const q = findings.length > 1 ? 'different' : first.detail ? 'merged' :
    first.file === 'b' ? 'singleOther' : first.severity === 'high' ? 'singleHigh' : 'singleMedium';
  const reply = await agent('skeptic',q);
  const verdicts = new Map(findings.map(f => [f.id,{
    upheld:reply === 'yes' || reply === 'reduce',
    correctedSeverity:reply === 'reduce' ? 'medium' : null,
  }]));
  const sevOf = f => verdicts.get(f.id).correctedSeverity || f.severity;
  const upheld = findings.filter(f => verdicts.get(f.id).upheld);
  observations.upheld = upheld.length;
  const targets = upheld.filter(f => ['critical','high'].includes(sevOf(f)))
    .sort((x,y) => rank(sevOf(x))-rank(sevOf(y))).slice(0,1);
  const refuted = new Set();
  if (targets.length) {
    const q = targets[0].file === 'b' ? 'refuteOther' : 'refute';
    if (await agent('critic',q) === 'rejected') refuted.add(targets[0].id);
  }
  return String(upheld.filter(f => !refuted.has(f.id)).length);
}

/* One-turn records for the ranked fixtures. Only the test for the original
   sees the unsplit 96-row world. The launcher always gets a bounded part. */
export function schedule(world) {
  const lines = world.split('\n').filter(line => line && !line.startsWith('#'));
  const requests = [];
  for (let i = 0; i < lines.length; i += 2) {
    const [,id,agent,prompt] = /^turn (\d+) (\w+) (\w+) 1$/.exec(lines[i]);
    const [,owner,offset,reply] = /^at (\d+) (\d+) (\w+)$/.exec(lines[i+1]);
    assert.equal(owner,id);
    requests.push({id:Number(id),agent,prompt,delay:Number(offset),reply,
      text:lines[i]+'\n'+lines[i+1]+'\n'});
  }
  assert.equal(new Set(requests.map(r => r.id)).size,requests.length);
  return requests;
}

function start(port,args,agent,obs) {
  const [required,data] = {audit:['audit','http'],panel:['GLSJ','build'],
    context:['FVE','shards'],sections:['SV']}[port];
  if (port === 'sections') {
    if (args[0] !== required) stop('NoRole');
    if (args.length < 3 || !args.slice(1).every(Boolean)) stop('NoFile');
    return originalSections(agent,args.slice(1));
  }
  if (!args.includes(required)) stop('NoRole');
  if (!args.includes(data)) stop(port === 'audit' ? 'NoHTTP' : 'NoFile');
  if (port === 'panel') return originalPanel(agent);
  if (port === 'context') return originalContext(agent,obs);
  return originalAudit(agent)();
}

// Drain all continuations after each delivery before advancing virtual time.
// No timer, real agent, file, environment or network access enters a call.
export async function reference({port,world,args}) {
  const requests = schedule(world), pending = [], calls = [], obs = {};
  let now = 0, settled = 0, done = false, output, failure;
  function agent(role,q) {
    const i = requests.findIndex(r => r.agent === role && r.prompt === q);
    assert.ok(i >= 0,'unscheduled '+role+' '+q);
    const [request] = requests.splice(i,1);
    const end = now+Math.min(10,request.delay);
    calls.push({id:request.id,role,q,start:now,end});
    return new Promise((resolve,reject) => pending.push({...request,end,resolve,reject}));
  }
  Promise.resolve().then(() => start(port,args,agent,obs)).then(
    result => { output = result; done = true; },
    err => { failure = err; done = true; });
  for (;;) {
    await setImmediate();
    if (!pending.length) break;
    pending.sort((l,r) => l.end-r.end || l.id-r.id);
    const task = pending.shift();
    now = task.end;
    const expired = task.delay >= 10;
    settled = Math.max(settled,now+Number(expired));
    const fault = expired ? 'TimedOut' :
      ({denied:'Denied',thrown:'Transport',junk:'Malformed'})[task.reply];
    if (fault) task.reject(new Failure(fault));
    else task.resolve(task.reply === 'blank' ? null : task.reply);
  }
  if (failure && !(failure instanceof Failure)) throw failure;
  assert.ok(done,'reference stalled');
  assert.deepEqual(requests,[],'skipped scheduled work');
  const status = Number(!!failure);
  if (failure) output = failure.message;
  if (port === 'sections' && !failure) {
    const {shipped,held} = output;
    obs.shipped = shipped;
    obs.held = held;
    output = args.slice(1).map(id => shipped.includes(id) ? 'S' : held.includes(id) ? 'H' :
      calls.some(c => c.role === 'verify' && c.q === 'p'+id) ? 'V' : 'D').join('');
  }
  return {output,status,calls,finish:now,settled,obs};
}
