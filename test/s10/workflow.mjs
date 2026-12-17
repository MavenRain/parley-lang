/* Differential tests for the JavaScript control slices and JSPI host.
   Freeze the expected observations before loading a compiled image. */
import assert from 'node:assert/strict';
import { reviews, pairs, rounds, ids, controls } from './vectors.mjs';
import { reference, schedule } from './reference.mjs';

const cases = [], batches = [];
let checks = 0;
function eq(actual,expected,label) {
  assert.deepEqual(actual,expected,label);
  ++checks;
}

async function expected(fixture) {
  const want = await reference(fixture);
  const {name,port,output,status,starts,finish} = fixture;
  eq([want.output,want.status,want.calls.length,want.finish],
    [output,status,starts,finish],port+' '+name);
  if (port === 'context' && name === 'duplicate')
    eq(want.obs,{keys:1,upheld:1});
  if (port === 'context' && starts < 4)
    eq(want.calls.filter(c => c.role === 'critic'),[]);
  return want;
}

for (const v of [...reviews(),...pairs()]) cases.push({...v,want:await expected(v)});
for (const v of rounds()) {
  const whole = await expected({...v,port:'sections',output:v.outcomes,status:v.status ?? 0,args:['SV',...ids]});
  const requests = schedule(v.world);
  if (v.name === 'round') {
    eq(whole.obs,{shipped:ids.slice(0,15),held:[]});
    eq(whole.calls.filter(c => c.q === 'p16').map(c => [c.role,c.end]),
      [['scout',1],['scout',3],['scout',5]]);
    eq(whole.calls.filter(c => c.q === 'p15').map(c => [c.role,c.end]),
      [['scout',2],['scout',4],['verify',6]]);
  }
  const parts = [];
  for (let i = 0; i < ids.length; i += 2) {
    const slice = ids.slice(i,i+2);
    const includes = question => slice.includes(question.slice(1));
    const calls = whole.calls.filter(c => includes(c.q));
    const finish = Math.max(...calls.map(c => c.end));
    const world = requests.filter(r => includes(r.prompt)).map(r => r.text).join('');
    const part = {port:'sections',name:v.name+' '+slice,args:['SV',...slice],world};
    const want = await reference(part);
    eq([want.calls,want.finish,want.status,want.output],
      [calls,finish,whole.status,whole.status ? whole.output : whole.output.slice(i,i+2)],part.name);
    parts.push({...part,want});
  }
  batches.push({name:v.name,whole,parts});
}
console.log('S10 reference:',cases.length,'cases,',batches.length,'full rounds,',
  controls.length,'separate controls');

// Only load the host after the reference has completed.
const { prepare, environment, openWorkflow } = await import('../../runtime/runner.mjs');
const { spawnSync } = await import('node:child_process');
const { mkdtempSync, readFileSync, writeFileSync, rmSync } = await import('node:fs');
const bytes = s => new TextEncoder().encode(s);
const utf8 = b => new TextDecoder('utf-8',{fatal:true}).decode(b);
const deno = typeof Deno !== 'undefined';
const root = mkdtempSync('build/ports.');
const file = root+'/case.world';
const images = new Map();
let sources = 0, processes = 0, runs = 0;

// P, W, argument count and byte limit. These are the expected upper bounds,
// independent of the manifest, the CLI budget report and the actual trace.
const limits = {
  audit:[7,20111,2,8], panel:[4,20072,2,8], context:[4,20072,2,8],
  sections:[12,20167,3,2], follow:[2,20028,0,0], exhaust:[1,20015,0,0],
  race:[2,20028,0,0], stream:[1,20018,0,0], tags:[0,20056,6,8],
  reverseTags:[0,20056,6,8], empty:[0,20011,1,8], allEmpty:[0,20056,6,8],
};
const source = port => port === 'compare' ? 'test/s10/compare.lang' : 'examples/ports/'+port+'.lang';
const budget = (p,w) => 'P='+p+' W='+w+'ms\n';
function command(bin,args,status = 0) {
  const res = spawnSync(bin,args,{encoding:'utf8',timeout:30000,
    env:{PATH:'/opt/homebrew/bin:/usr/bin:/bin',DENO_NO_UPDATE_CHECK:'1'}});
  eq(res.status,status,bin+' '+args.join(' ')+' '+String(res.error ?? res.stderr));
  return res;
}
const cli = (...args) => command('build/langc',args).stdout;
function refuses(code,f) {
  assert.throws(f,{code});
  ++checks;
}

async function compile(port,entry) {
  if (images.has(entry)) return images.get(entry);
  const src = source(port), path = root+'/'+entry+'.mjs';
  eq(cli('bounds',src,entry),budget(...limits[entry]));
  cli('build',src,'--entry',entry,'-o',path);
  eq(cli('scan',src,entry,path),'ok\n');
  const script = readFileSync(path,'utf8');
  const [,body,hash] = /^#!\/opt\/homebrew\/bin\/node --experimental-wasm-jspi\nconst wasmBase64 = '([A-Za-z0-9+/=]+)';\nconst moduleSHA384 = '([a-f0-9]{96})';\n/.exec(script);
  const image = await openWorkflow(body,hash);
  const m = image.manifest;
  eq([m.abi,m.entry,m.writes,m.p,m.w,m.inputCount,m.inputBytes],[1,entry,0,...limits[entry]]);
  eq([m.events,m.eventBytes,m.replyBytes],[entry === 'stream' ? 3 : 0,entry === 'stream' ? 12 : 0,32*m.p]);
  eq(m.sessionBytes,entry === 'follow' ? 2*(65536+32) : undefined);
  eq(m.w,20002+m.inputCount*(m.inputBytes+1)+13*m.p+m.events);
  const reject = (code,caps,args = []) =>
    refuses(code,() => prepare(image,bytes(''),args,{...environment(),...caps}));
  reject('UnaccountedWork',{retries:1});
  reject('UnaccountedWork',{extraPrompts:1});
  reject('UnsupportedDeadline',{deadline:m.w-1});
  reject('InputLimit',{},Array(m.inputCount+1).fill(''));
  if (m.inputCount) reject('InputLimit',{},['x'.repeat(m.inputBytes+1)]);
  if (m.p) {
    reject('Unavailable',{providers:0});
    reject('NoCapacity',{slots:m.p-1});
  }
  const result = {path,image,m};
  images.set(entry,result);
  return result;
}

// Pin the actual model, prompt and terminal bytes. A world reference by
// name must not hide an accidental change in the meaning of that name.
const roles = {primary:'audit',reserve:'second',clerk:'clerk',scout:'scout',verify:'verify',
  a:'gate',b:'logic',c:'scan',judge:'adjudicate',finder:'finder',skeptic:'verify',critic:'escalate'};
const questions = {
  discover:'discover',auditA:'audit-A',auditB:'audit-B',
  ruleAB:'rule-A-ready-B-needs-work',ruleBA:'rule-A-needs-work-B-ready',
  ruleAA:'rule-A-ready-B-ready',ruleBB:'rule-A-needs-work-B-needs-work',
  verifyA:'verify-A-superseded',verifyB:'verify-B-superseded',
  checkA:'gate',checkB:'logic',checkC:'scan',full:'adjudicate-ABC',
  noA:'adjudicate-_BC',noB:'adjudicate-A_C',noC:'adjudicate-AB_',
  onlyA:'adjudicate-A__',onlyB:'adjudicate-_B_',left:'shard-left',right:'shard-right',
  merged:'verify-a:7-high-right-also-left',singleMedium:'verify-a:7-medium-left',
  singleHigh:'verify-a:7-high-right',singleOther:'verify-b:7-high-right',
  different:'verify-a:7-b:7',refute:'refute-a:7',refuteOther:'refute-b:7',
};
const answers = {
  joined:'AB',apart:'A+B',good:'ready',revise:'needs-work',awardA:'A',awardB:'B',
  upheld:'upheld',corrected:'correct-ready',blank:'',junk:'?',denied:[4],thrown:[7,0],
  ship:'ship',hold:'hold',gateOK:'A',finding:'B',dispute:'C',accept:'fix',decline:'reject',
  lowKey:'a:7-medium',highKey:'a:7-high',otherKey:'b:7-high',yes:'upheld',no:'dismissed',
  reduce:'to-medium',rejected:'refuted',survives:'stands',
};
for (const id of ids) {
  questions['p'+id] = id;
  answers['c'+id] = id;
}
const byEnd = (l,r) => l.end-r.end || l.id-r.id;
function expectedTrace(calls,world) {
  const rows = schedule(world);
  return calls.map(({id,role,q,start,end}) => {
    const {reply,delay} = rows.find(r => r.id === id);
    const terminal = delay >= 10 ? [1] : answers[reply];
    return {id,model:roles[role],prompt:questions[q],start,end,terminal};
  }).sort(byEnd);
}

function observe(job) {
  const calls = new Map(), trace = [], leases = [];
  const dispatch = job.dispatch.bind(job);
  job.dispatch = (lease,turn) => {
    const {start,d} = job.owner(lease);
    calls.set(lease,{id:turn.id,model:d.model,prompt:turn.prompt,start});
    leases.push({lease,turn});
    return dispatch(lease,turn);
  };
  const read = job.read.bind(job);
  job.read = (lease,off,cap) => {
    const {point,terminal} = job.chosen;
    const kind = read(lease,off,cap);
    if (kind === 2 && terminal) {
      const value = point.tag ? [point.fault,point.reason].filter(n => n !== undefined) : utf8(point.bytes);
      trace.push({...calls.get(lease),end:job.now,terminal:value});
    }
    return kind;
  };
  return {trace,leases};
}

function launch({path,m},args,output,status,mock = true) {
  const flags = deno ? ['run','--no-config','--no-lock','--no-remote','--cached-only',
    '--no-prompt','--allow-read='+path+','+file] : ['--experimental-wasm-jspi','--unhandled-rejections=strict'];
  const options = mock ? ['--mock',file] : [];
  const res = command('/opt/homebrew/bin/'+(deno ? 'deno' : 'node'),
    [...flags,path,...options,...args],status);
  eq([res.stdout,res.stderr],[output,budget(m.p,m.w)+(status === 2 ? 'MockWorld\n' : '')],m.entry);
  ++processes;
}

async function check({port,entry = port,name,args,world,want}) {
  const label = entry+' '+name;
  const compiled = await compile(port,entry);
  const {m,image} = compiled;
  const {status,output,finish,settled,calls,events = 0,reused = 0,cancelled = 0} = want;
  const starts = calls?.length ?? want.starts;
  writeFileSync(file,world);
  const actual = cli('mock',source(port),entry,file,...args);
  eq(actual,'exit "'+output+'" '+(status ? 'HandledFailure' : 'Success')+'\n',label);
  ++sources;
  const job = prepare(image,bytes(world),args);
  const {trace,leases} = observe(job);
  for (const d of job.table.values())
    eq([d.turn,d.grace,d.reply,d.mode,d.provider],[10,1,32,0,2],label);
  const r = await job.run();
  eq([r.output,r.status,r.started,r.finished,r.settled,r.events,r.cancelled],
    [output,status,starts,finish,settled,events,cancelled],label);
  if (calls) {
    eq(trace,expectedTrace(calls,world),label);
    eq(job.turns.every(t => t.used),true,label);
  }
  if (cancelled) {
    const losers = leases.filter(({lease}) => job.stopped.has(lease));
    eq(losers.length,cancelled,label);
    for (const {lease,turn} of losers) {
      eq(job.publish(lease,turn),false,label);
      job.broken(lease);
      eq([job.cancel(lease),job.owner(lease),job.terminals,job.cancelled],[0,null,1,1],label);
    }
  }
  if (entry === 'follow' || entry === 'exhaust')
    eq(trace.map(t => t.prompt),entry === 'follow' ? ['A','B'] : ['A'],label);
  eq([job.opened,job.closed,job.reused],[starts-reused,starts-reused,reused],label);
  eq([job.live,job.slots.every(s => !s.lease && !s.session),r.terminals+cancelled],[0,true,starts],label);
  eq(r.charged,settled+2+args.reduce((n,x) => n+bytes(x).length+1,0)+2*starts+events+Math.ceil(m.steps/1000),label);
  eq(r.charged <= m.w && starts <= m.p && settled <= 11*m.p,true,label);
  await assert.rejects(job.run(),{code:'Reentry'});
  ++checks;
  ++runs;
  launch(compiled,args,output,status);
  return {...r,trace,p:m.p,w:m.w};
}

function report(name,r) {
  console.log('S10',name,'output='+r.output,'calls='+r.started,'finish='+r.finished,
    'settled='+r.settled,'charged='+r.charged,'P='+r.p,'W='+r.w+'ms');
}

async function checkRound({name,whole,parts}) {
  const codes = {S:'shipped',H:'held',D:'noScout',V:'noVerdict'};
  const src = source('sections');
  const world = parts.map(p => p.world).join('');
  const result = [];
  for (const part of parts) result.push(await check(part));
  for (const [i,task] of ['frontEight','backEight'].entries()) {
    eq(cli('bounds',src,task),budget(48,20626));
    writeFileSync(file,parts.slice(i*4,i*4+4).map(p => p.world).join(''));
    const list = whole.status ? Array(8).fill('cons (stopped TimedOut)') :
      [...whole.output.slice(i*8,i*8+8)].map(c => 'cons '+codes[c]);
    eq(cli('mock',src,task,file),list.join(' (')+' nil'+')'.repeat(7)+'\n',name);
    ++sources;
  }
  const trace = result.flatMap(r => r.trace).sort(byEnd);
  eq(trace,expectedTrace(whole.calls,world),name);
  const sum = key => result.reduce((n,r) => n+r[key],0);
  const fault = result.find(r => r.status);
  const output = fault?.output ?? result.map(r => r.output).join('');
  eq([output,Number(!!fault),sum('started'),Math.max(...result.map(r => r.finished)),
    Math.max(...result.map(r => r.settled))],
    [whole.output,whole.status,whole.calls.length,whole.finish,whole.settled],name);
  eq([sum('p'),sum('w'),11*sum('p')],[96,8*20002+8*9+96*13,1056],name);
  // One millisecond per timed-out turn. Overlapping cleanup counts once
  // in the settlement clock, twice in the work of the two failed scouts.
  const work = trace.reduce((n,t) => n+t.end-t.start+
    Number(Array.isArray(t.terminal) && t.terminal[0] === 1),0);
  const totals = {'all attempts':[864,432],cleanup:[176,88]};
  eq([work,sum('settled')],totals[name] ?? [53,27],name);
  eq(work <= 1056 && sum('charged') <= sum('w'),true,name);
  console.log('S10',name,'attempt wait='+work,'shared finish='+whole.finish,'shared settled='+whole.settled);
  if (name === 'round') {
    eq([...output].filter(c => c === 'S').length,15);
    eq([...output].filter(c => c === 'H').length,0);
    eq(output.slice(-1),'D');
    eq(trace.filter(c => c.model === 'verify' && c.prompt === '16'),[]);
  }
  report(name+' serial total',{output,started:sum('started'),finished:sum('finished'),
    settled:sum('settled'),charged:sum('charged'),p:sum('p'),w:sum('w')});
}

try {
  for (const c of cases) {
    const r = await check(c);
    if (['contested','unopposed','contested ABC','all empty','duplicate','not upheld','deadline'].includes(c.name))
      report(c.port+' '+c.name,r);
  }
  for (const b of batches) await checkRound(b);
  for (const [entry,world,output,status,starts,finish,settled,events,reused,cancelled] of controls) {
    const r = await check({port:'controls',entry,name:output,world,args:[],
      want:{output,status,starts,finish,settled,events,reused,cancelled}});
    if (entry === 'race') eq(r.trace.map(t => t.id),[status ? 2 : 1]);
    if (entry === 'stream' && output === 'AB:Denied') eq(r.preview,'AB');
    report(entry,r);
  }
  const equal = Array(6).fill('水');
  for (const [entry,args,output] of [
    ['tags',equal,'same'],['reverseTags',equal,'same'],['tags',[...equal.slice(1),'氳'],'smaller'],
    ['reverseTags',['氳','水'],'larger'],['tags',['水a'],'larger'],['reverseTags',['水a'],'smaller'],
    ['empty',[],'absent'],['empty',[''],'eq'],['empty',['水'],'gt'],
    ['allEmpty',Array(6).fill(''),'eq'],['allEmpty',['','','','','','水'],'gt'],
  ]) {
    await check({port:'compare',entry,name:output,args,world:'',
      want:{output,status:0,starts:0,finish:0,settled:0}});
  }
  // The default schedule contains no work. No arguments means no role roster.
  for (const entry of ['sections','audit','panel','context']) launch(images.get(entry),[],'NoRole',1,false);
  launch(images.get('race'),[],'',2,false);
  console.log('S10 JSPI:',images.size,'scanned images,',sources,'source results,',
    runs,'observed runs,',processes,'launcher processes,',checks,'checks, zero live prompts');
} finally {
  rmSync(root,{recursive:true,force:true});
}
