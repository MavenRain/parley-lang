/* Compare checked source observations against independently scheduled
   JSPI images. Nothing in this test resolves a real provider. */
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { environment, prepare, openWorkflow } from '../../runtime/runner.mjs';
import { sessions } from './sessions.mjs';

const dir = mkdtempSync('build/dialog.');
const source = 'test/s8/turns.lang';
const file = dir+'/mock.world';
const images = new Map();
const bytes = s => new TextEncoder().encode(s);
const full = readFileSync('test/s8/two.world','utf8');
let assertions = 0, comparisons = 0;

function eq(got,want,label) { assert.deepEqual(got,want,label); ++assertions; }
function command(bin,args,status = 0) {
  const res = spawnSync(bin,args,{encoding:'utf8',timeout:30000,
    env:{PATH:'/opt/homebrew/bin:/usr/bin:/bin',DENO_NO_UPDATE_CHECK:'1'}});
  eq(res.status,status,bin+' '+args.join(' ')+' '+String(res.error ?? res.stderr));
  return res;
}
async function compile(name) {
  const path = dir+'/'+name+'.mjs';
  command('build/langc',['build',source,'--entry',name,'-o',path]);
  eq(command('build/langc',['scan',source,name,path]).stdout,'ok\n');
  const image = readFileSync(path,'utf8');
  const [,body,hash] = /^#!\/opt\/homebrew\/bin\/node --experimental-wasm-jspi\nconst wasmBase64 = '([A-Za-z0-9+/=]+)';\nconst moduleSHA384 = '([a-f0-9]{96})';\n/.exec(image);
  const loaded = await openWorkflow(body,hash);
  images.set(name,loaded);
  return loaded;
}
async function check(name,world,output,starts,sessions,status = 0,args = []) {
  const image = images.get(name) ?? await compile(name);
  writeFileSync(file,world);
  const oracle = command('build/langc',['mock',source,name,file,...args]);
  eq(oracle.stdout,'exit "'+output+'" '+(status ? 'HandledFailure' : 'Success')+'\n',name);
  const job = prepare(image,bytes(world),args);
  const result = await job.run();
  eq([result.output,result.status,result.started],[output,status,starts],name);
  eq([job.opened,job.closed,job.reused],[sessions,sessions,starts-sessions],name);
  eq([job.live,job.slots.every(s => !s.lease),job.terminals+job.cancelled],[0,true,starts]);
  eq(result.charged <= image.manifest.w && starts <= image.manifest.p,true);
  await assert.rejects(job.run(),{code:'Reentry'});
  ++comparisons;
  return result;
}

const row = (id,name,answer,ms = 1,agent = 'bot') =>
  'turn '+id+' '+agent+' '+name+' 0\nat '+id+' '+ms+' '+answer+'\n';
const one = row(1,'a','okA');
const second = row(2,'b','okB');
const third = row(3,'c','okC');
const ordinary = one+second+third;
try {
  const pair = await compile('twice');
  const m = pair.manifest;
  eq([m.abi,m.p,m.w,m.events,m.eventBytes,m.replyBytes,m.turns.length],
     [1,2,20040,8,32,24,1]);
  eq(m.sessionBytes,2*65536+24,'bounded private session storage');
  const storage = m.sessionBytes+m.eventBytes+m.replyBytes;
  assert.throws(() => prepare(pair,bytes(full),[],{...environment(),storage:storage-1}),
    {code:'NoCapacity'});
  const exact = prepare(pair,bytes(full),[],{...environment(),storage});
  eq((await exact.run()).output,'水🚲');
  const mutated = prepare(pair,bytes(full),[]);
  mutated.mem.setUint8(m.turns[0]+3,3);
  await assert.rejects(mutated.run(),{code:'AdapterFailure'});
  eq(mutated.started,0);
  await check('nothing','','empty',0,0);
  await check('stopOne',one,'B',1,1);
  await check('stopTwo',one+second,'水🚲',2,1);
  await check('stagger',one+row(2,'c','okB')+row(3,'b','okC'),'A',3,1);
  const t = await check('twice',full,'水🚲',2,1);
  eq([t.events,t.preview,t.finished,t.stamp],[5,'🚲',5,2]);
  await check('begin',full,'B',2,1);
  await check('cached',full,'cached',2,1);
  await check('startLog',full,'tool',3,1);
  await check('endLog',full,'quiet',3,1);
  await check('nested',full,'A',3,1);
  await check('input',second+third,'A',2,1,0,['B']);
  await check('restart',one+second+row(3,'a','okB')+row(4,'c','okC'),'A',4,2);
  const peers = row(1,'a','okA',6)+row(2,'a','okB',2)+row(3,'b','okB')+row(4,'c','okC',3);
  await check('parallelL',peers,'水🚲',4,2);
  await check('parallelR',peers,'A',4,2);
  const win = await check('win',row(1,'a','okA',2)+row(2,'c','okA',1,'other'),'B',2,2);
  eq(win.cancelled,1);
  const tail = await check('win',one+row(2,'c','okA',2,'other')+row(3,'b','okB',3),'B',3,2);
  eq(tail.cancelled,1);
  const outcomes = [['okA','B',1],['refused','Refused',1],['lost','LostSession',1],
    ['abort','Cancelled',1],['okA','TimedOut',10],['large','Over',1],['wide','Over',1]];
  for (const [tag,want,at] of outcomes) {
    const status = Number(want !== 'B');
    const w = row(1,'a',tag,at);
    const a = await check('askOne',w,want,1,1,status);
    const b = await check('justOne',w,want,1,1,status);
    for (const k of ['status','output','started','events','terminals','finished','stamp','settled'])
      eq(a[k],b[k],'one-turn ask '+k);
    for (const depth of [0,1,2]) {
      const path = [one,second].slice(0,depth).join('')+
        row(depth+1,['a','b','c'][depth],tag,at);
      if (!status && depth < 2) continue;
      const x = await check('thrice',path,want,depth+1,1,status);
      const y = await check('same',path,want,depth+1,1,status);
      for (const k of ['status','output','events','finished','stamp','settled']) eq(x[k],y[k],k);
    }
  }
  const loss = one+'turn 2 bot b 0\nat 2 0 snap\nat 2 1 lost\nat 2 1 okB\n';
  await check('endLog',loss,'水',2,1);
  await check('nested',loss,'LostSession',2,1,1);
  await check('endLog','turn 1 bot a 0\nat 1 0 delta\nat 1 0 wide\n','é',1,1);
  const overflow = 'turn 1 bot a 0\n'+('at 1 0 delta\n').repeat(5)+'at 1 0 okA\n';
  const r = await check('twice',overflow,'Over',1,1,1);
  eq([r.events,r.terminals],[4,1]);
  const long = Array.from({length:64},(_,i) => row(i+1,'a','okC',0)).join('');
  await check('longest',long,'A',64,1);

  const late = prepare(pair,bytes(ordinary),[]);
  const dispatch = late.dispatch.bind(late);
  let stale;
  late.dispatch = (lease,turn) => {
    if (!stale) stale = {lease,turn};
    else {
      eq(stale.lease & 255,lease & 255);
      eq(lease-stale.lease,256);
      eq(late.publish(stale.lease,stale.turn),false);
      eq(late.cancel(stale.lease),-1);
      late.broken(stale.lease);
      eq(late.owner(lease).failed,false);
    }
    return dispatch(lease,turn);
  };
  eq((await late.run()).output,'水🚲');
  const missing = prepare(images.get('parallelL'),bytes(one+row(2,'a','okB',8)),[]);
  await assert.rejects(missing.run(),{code:'MockWorld'});
  eq([missing.opened,missing.closed,missing.live,missing.cancelled],[2,2,0,1]);
  const abort = prepare(pair,bytes(ordinary),[]);
  abort.dispatch = () => Promise.reject(new Error('offline'));
  const broken = await abort.run();
  eq([broken.output,broken.started,abort.closed],['Transport',1,1]);
  const cli = dir+'/twice.mjs';
  const deno = typeof Deno !== 'undefined';
  const flags = deno ? ['run','--no-config','--no-lock','--no-remote','--cached-only',
    '--no-prompt','--allow-read=build,test/s8'] : ['--experimental-wasm-jspi'];
  const result = command('/opt/homebrew/bin/'+(deno ? 'deno' : 'node'),
    [...flags,cli,'--mock','test/s8/two.world']);
  eq([result.stdout,result.stderr],['水🚲','P=2 W=20040ms\n']);
  console.log('S8 JSPI: '+images.size+' images, '+comparisons+' oracle results, '+
    assertions+' checks, zero live prompts');
  await sessions(compile);
} finally {
  rmSync(dir,{recursive:true,force:true});
}
