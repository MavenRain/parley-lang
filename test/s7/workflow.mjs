/* Use checked executable images. The only SDKs here are the in-memory
   peers from fixtures.mjs. Child launches cover mock and refusal only. */
import { mkdtempSync, readFileSync, readdirSync, unlinkSync, rmdirSync, statSync, mkdirSync,
         renameSync, writeFileSync,
         symlinkSync, realpathSync } from 'node:fs';
import { spawnSync, spawn } from 'node:child_process';
import process from 'node:process';
import assert from 'node:assert/strict';
import { openWorkflow, prepareProviders, checkedRoot, invocation, hostRoots, recheck,
         installedProvider, environment, codexArgs } from '../../runtime/runner.mjs';
import { fixture, message, completed, sleep, hidden, delta, answer, pins,
         descriptor } from './fixtures.mjs';

const isDeno = typeof Deno !== 'undefined';
const runtime = isDeno ? '/opt/homebrew/bin/deno' : '/opt/homebrew/bin/node';
const suite = 'test/s7/providers.lang';
const dir = mkdtempSync('build/providers.');
const entries = ['acp','codex','piAgent','raceL','raceR','twice','ordered','stream','cached',
                 'afterRead','afterWrite'];
const cases = new Map();
const hashes = new Map();
const created = [];
let assertions = 0;
function eq(got,want,why = 'S7 workflow result') { assert.deepEqual(got,want,why); ++assertions; }
function command(bin, args, status = 0, extra = {}) {
  const result = spawnSync(bin,args,{encoding:'utf8',timeout:30000,
    env:{DENO_NO_UPDATE_CHECK:'1',PATH:'/opt/homebrew/bin:/usr/bin:/bin',...extra}});
  eq(result.status,status,bin+' '+args[0]+' '+String(result.error ?? result.stderr));
  return result;
}
function compile() {
  for (const entry of entries) {
    const path = dir+'/'+entry+'.mjs';
    command('build/langc',['build',suite,'--entry',entry,'-o',path]);
    created.push(path);
    eq(command('build/langc',['scan',suite,entry,path]).stdout,'ok\n');
    const source = readFileSync(path,'utf8');
    const fields = /^#!\/opt\/homebrew\/bin\/node --experimental-wasm-jspi\nconst wasmBase64 = '([A-Za-z0-9+/=]+)';\nconst moduleSHA384 = '([a-f0-9]{96})';\n/.exec(source);
    assert.ok(fields,'fixed self launcher for bounded Codex transport');
    eq(statSync(path).mode & 0o777,0o700,'owner-only executable');
    hashes.set(entry,fields[2]);
    cases.set(entry,openWorkflow(fields[1],fields[2]));
  }
  eq(readdirSync(dir).sort(),entries.map(n => n+'.mjs').sort(),'one file per entry');
}
function cli(args,status,extra,allowEnv = []) {
  const exe = dir+'/codex.mjs';
  const envList = ['NODE_PATH','NODE_OPTIONS','NODE_V8_COVERAGE',...allowEnv].join(',');
  const flags = isDeno ? ['run','--no-config','--no-lock','--no-remote','--cached-only',
    '--no-prompt',...(args[0] === '--live' ? ['--allow-sys=uid','--allow-read=build',
      '--allow-env='+envList] :
      ['--allow-read='+exe+',test/s7/codex.world',
       ...(allowEnv.length ? ['--allow-env='+allowEnv.join(',')] : [])])] :
    ['--experimental-wasm-jspi'];
  return command(runtime,[...flags,exe,...args],status,extra);
}
async function prepare(name,resolve,cap = 3,host = environment()) {
  return prepareProviders(await cases.get(name),[],cap,resolve,host);
}
async function perform(name,options = {},want = answer) {
  const sites = [];
  const task = await prepare(name,d => {
    const site = fixture(d.provider,{mode:d.mode,...options});
    sites.push(site);
    return site;
  });
  eq(sites.every(s => s.stats.sent === 0),true,'preflight must not dispatch');
  eq(task.provisional.byteLength+task.providers.payload.byteLength,
     task.m.eventBytes+task.m.replyBytes,'single bounded notice and reply reservation');
  const result = await task.run();
  eq(result.output,want);
  eq([task.live,task.slots.every(s => !s.lease)],[0,true]);
  await assert.rejects(task.run(),{code:'Reentry'});
  return {result,sites,task};
}
try {
  eq(environment().supported,true);
  eq(command('build/langc',['check',suite]).stdout,'ok\n');
  for (const name of ['write-race','write-join'])
    assert.match(command('build/langc',['check','test/s7/'+name+'.lang'],1).stderr,/TASK_INTERFERENCE/);
  compile();
  for (const name of entries.slice(0,3)) {
    const {result} = await perform(name);
    eq([result.started,result.status,result.terminals],[1,0,1]);
    for (const [code,label] of [
      ['content_filter','Refused'],['ETIMEDOUT','TimedOut'],['context_length_exceeded','Over'],
      [429,'Limited'],[403,'Denied'],[404,'Unavailable'],['ABORT_ERR','Cancelled'],
      ['ECONNRESET','Transport'],['invalid_response','MalformedReply'],
      ['session_not_found','LostSession'],['process_exit','ProcessExit'],['other','UnknownReason']
    ]) {
      const thrown = {code,message:hidden,stderr:hidden};
      const out = await perform(name,{thrown},label);
      eq(out.result.status,1);
      eq(out.sites[0].stats.sent,1);
    }
  }
  await perform('stream',{events:[delta('a'),delta('🚲')]},'🚲');
  const fills = await perform('stream',{events:[delta('水'),delta('🚲'),delta('a'),
    delta('b'),delta('c'),delta('d')]},'d');
  eq(fills.result.preview,'水🚲abcd','complete queued deltas');
  const snapshots = await perform('codex',{events:[message('a'),message('draft'),
    message(answer),completed({})]});
  eq(snapshots.result.preview,answer,'overlapping snapshot compaction');
  await perform('cached',{events:[message('x'),completed({})]},'missing');
  await perform('cached',{events:[message('x'),completed({cache_write_input_tokens:0})]},'present');
  for (const entry of ['raceL','raceR']) {
    const peers = [];
    const task = await prepare(entry,d => {
      const site = fixture(d.provider,d.provider === 1 ? {thrown:{status:403}} :
        {events:[],block:() => new Promise(() => {})});
      peers.push(site);
      return site;
    });
    const result = await task.run();
    eq([result.status,result.output,result.started,result.terminals,result.cancelled],
       [1,'Denied',3,1,2]);
    eq(peers.map(x => x.stats.sent),[1,1,1]);
    eq(peers.reduce((n,x) => n+x.stats.cancel,0),2);
    eq(task.live,0);
  }
  const twice = await perform('twice');
  eq([twice.result.started,twice.task.slots[0].generation],[2,2]);
  const ordered = await perform('ordered');
  eq(ordered.result.started,2);
  eq(ordered.sites.map(x => x.stats.thread.sandboxMode),['read-only','workspace-write']);
  for (const [name,mode,behavior] of [
    ['afterRead',0,{closing:() => new Promise(() => {})}],
    ['afterRead',0,{closing:() => { throw new Error(hidden); }}],
    ['afterWrite',1,{thrown:{code:'ETIMEDOUT'}}]
  ]) {
    const sites = [];
    const task = await prepare(name,d => {
      const site = fixture(d.provider,{mode:d.mode,...(d.mode === mode ? behavior : {})});
      sites.push(site);
      return site;
    });
    const result = await task.run();
    eq([result.output,result.status,result.terminals],['Denied',1,2]);
    eq(sites.find(s => s.sandbox !== mode).stats.sent,0,'unconfirmed isolation');
  }
  const clean = await perform('afterRead',{closing:() => sleep(3)});
  eq(clean.sites.find(s => s.sandbox === 1).stats.sent,1);
  // A Denied overlap refusal in ProviderQueue must leave slot and counters untouched.
  {
    const sites = [];
    const task = await prepare('ordered',d => {
      const site = fixture(d.provider,{mode:d.mode});
      sites.push(site);
      return site;
    });
    task.providers.running.set(999,{mode:1});
    await assert.rejects(task.run(),{code:'Denied'}); ++assertions;
    eq([task.started,task.slots[0].lease,sites.reduce((n,s) => n+s.stats.sent,0)],[0,0,0],
       'denied start leaves slot and counters untouched');
  }
  let calls = 0;
  const forbidden = () => { ++calls; throw new Error(hidden); };
  for (const cap of [0,1,2,-1,1.5,65,Infinity,undefined])
    await assert.rejects(prepareProviders(await cases.get('raceL'),[],cap,forbidden),
                         {code:'UnaccountedWork'});
  for (const [override,code] of [[{retries:1},'UnaccountedWork'],[{supervisor:false},'UnsupportedDeadline'],
       [{supported:false},'UnsupportedHost'],[{slots:0},'NoCapacity'],[{providers:0},'Unavailable']])
    await assert.rejects(prepare('codex',forbidden,1,{...environment(),...override}),{code});
  eq(calls,0);
  const pre = [];
  await assert.rejects(prepare('raceL', d => {
    const site = fixture(d.provider);
    pre.push(site);
    if (d.provider === 2) site.version = 'wrong';
    return site;
  }),{code:'Unavailable'});
  eq(pre.every(x => x.stats.sent === 0),true);
  const root = realpathSync(dir);
  const link = dir+'/alias';
  // Deno requires unrestricted read and write for its symlink API.
  if (isDeno) command('/bin/ln',['-s',root,link]);
  else symlinkSync(root,link);
  created.push(link);
  eq(checkedRoot(root).path,root);
  for (const path of ['/',root+'/..',root+'/alias',root+'/',dir,root+'/codex.mjs',root+'/none'])
    assert.throws(() => checkedRoot(path),{code:'Denied'});
  for (const n of [0,1,2])
    await assert.rejects(installedProvider(n,root),{code:'Unavailable'});
  for (const arg of ['', '-1', '1.0','0','-0','01','65','1\n','1e1'])
    assert.throws(() => invocation(['--live',arg,root,root,'--'],1),{code:'UnaccountedWork'});
  eq(invocation(['--','--live','1'],1).args,['--live','1']);
  eq(invocation(['--mock','x','--live'],1).args,['--live']);
  const mocked = cli(['--mock','test/s7/codex.world'],0);
  eq([mocked.stdout,mocked.stderr],[answer,'P=1 W=21540ms\n']);
  const denied = cli(['--live','0',root,root,'--'],2);
  eq([denied.stdout,denied.stderr],['','UnaccountedWork\n']);
  // An ambient relay variable without a ticket for this module and
  // parent leaves ordinary argument handling unchanged.
  const codexHash = hashes.get('codex');
  for (const raw of ['1', JSON.stringify({hash:'0'.repeat(96),parent:process.pid}),
                     JSON.stringify({hash:codexHash,parent:1}), 'x'.repeat(20000)]) {
    const cPlain = cli(['exec','--experimental-json'],2,{PARLEY_CODEX:raw},['PARLEY_CODEX']);
    eq([cPlain.stdout,cPlain.stderr],['','InputLimit\n'],'no codex relay output');
    const pPlain = cli(['--live','1',root,root,'--pi-child'],2,{PARLEY_PI:raw},['PARLEY_PI']);
    eq([pPlain.stdout,pPlain.stderr],['','Denied\n'],'no pi relay output');
  }
  // Frames use fd 1 directly. Opening the stdout stream makes that
  // descriptor nonblocking, and a full pipe then fails synchronous writes.
  if (!isDeno) eq(/process\.std(out|err)/.test(readFileSync('runtime/runner.mjs','utf8')),false,
                  'runner never opens a stdio stream');
  const work = root+'/workspace', sdk = root+'/installation', empty = sdk+'/empty';
  for (const path of [work,sdk,empty]) mkdirSync(path,{mode:0o700});
  try {
    const exe = root+'/codex.mjs';
    const paths = hostRoots(work,sdk,exe);
    eq(paths.root.path,work);
    eq(paths.home.path,empty);
    eq(recheck(paths,0),undefined);
    eq(recheck(paths,1),undefined);
    if (!isDeno) {
      // Relay child must enforce live env guards (NODE_OPTIONS) and exit promptly on SIGTERM while waiting on stdin.
      const codexImg = await cases.get('codex');
      const offset = codexImg.manifest.turns[0];
      const cArgs = codexArgs(descriptor(1),work);
      const baseTicket = {paths,offset,hash:codexHash,cap:1,probe:false,parent:process.pid,remaining:1450};
      const tainted = command(runtime,['--experimental-wasm-jspi',exe,...cArgs],0,
        {PARLEY_CODEX:JSON.stringify(baseTicket),NODE_OPTIONS:'--no-warnings'});
      eq([JSON.parse(tainted.stdout),tainted.stderr],[{type:'turn.failed',error:{parleyFault:4}},'']);
      const probeTicket = {...baseTicket,probe:true,remaining:5000};
      const child = spawn(runtime,['--experimental-wasm-jspi',exe,...cArgs],{
        stdio:['pipe','pipe','pipe'],
        env:{PATH:'/opt/homebrew/bin:/usr/bin:/bin',PARLEY_CODEX:JSON.stringify(probeTicket)}
      });
      await sleep(80);
      child.kill('SIGTERM');
      const exited = await Promise.race([
        new Promise(r => child.once('exit',(code,sig) => r({code,sig}))),
        sleep(1500).then(() => { child.kill('SIGKILL'); return null; })
      ]);
      eq(exited !== null,true,'codexChild exits promptly on SIGTERM while awaiting stdin');
    }
    const scratch = root+'/owned-fixture.mjs';
    writeFileSync(scratch,'first',{flag:'wx'});
    try {
      const before = hostRoots(work,sdk,scratch);
      writeFileSync(scratch,'other',{flag:'r+'});
      assert.throws(() => recheck(before,0),{code:'Denied'});
      ++assertions;
    } finally { unlinkSync(scratch); }
    // The data-volume firmlink spelling of the same directories, which
    // realpath preserves on APFS, and real existing overlapping paths.
    const data = '/System/Volumes/Data';
    const nestedSdk = sdk+'/nested', nestedExe = work+'/program.mjs';
    mkdirSync(nestedSdk,{mode:0o700});
    writeFileSync(nestedExe,'ok',{flag:'wx'});
    try {
      for (const [a,b,c] of [[sdk,sdk,exe],[empty,sdk,exe],[root,sdk,exe],
               [nestedSdk,sdk,exe],[work,sdk,nestedExe],[root+'/alias/workspace',sdk,exe],
               [data+empty,sdk,exe],[data+nestedSdk,sdk,exe],[work,data+sdk,exe],
               [work,sdk,data+exe]]) {
        assert.throws(() => hostRoots(a,b,c),{code:'Denied'}); ++assertions;
      }
    } finally { unlinkSync(nestedExe); rmdirSync(nestedSdk); }
    const move = root+'/old';
    renameSync(work,move);
    mkdirSync(work,{mode:0o700});
    try { assert.throws(() => recheck(paths,0),{code:'Denied'}); ++assertions; }
    finally { rmdirSync(work); renameSync(move,work); }
    for (const base of [empty,work]) {
      const file = base+'/config';
      writeFileSync(file,hidden,{flag:'wx'});
      try {
        assert.throws(() => recheck(paths,1),{code:'Denied'}); ++assertions;
        if (base === empty) assert.throws(() => recheck(paths,0),{code:'Denied'});
      } finally { unlinkSync(file); }
    }
    const noSdk = cli(['--live','1',work,sdk,'--'],2);
    eq([noSdk.stdout,noSdk.stderr],['','Unavailable\n']);
    const deps = sdk+'/node_modules', publisher = deps+'/@openai', pkg = publisher+'/codex-sdk';
    const dist = pkg+'/dist', manifest = pkg+'/package.json', js = dist+'/index.js';
    for (const sub of [deps,publisher,pkg,dist]) mkdirSync(sub);
    try {
      writeFileSync(js,'globalThis.unverifiedImport = true;',{flag:'wx'});
      for (const [name,version] of [pins[1],[pins[1][0],'0.177.3'],['unexpected','0.177.4']]) {
        writeFileSync(manifest,JSON.stringify({name,version}),{flag:'wx'});
        try {
          await assert.rejects(installedProvider(1,sdk),{code:'Unavailable'});
          eq(globalThis.unverifiedImport,undefined);
          ++assertions;
        } finally { unlinkSync(manifest); }
      }
    } finally {
      unlinkSync(js);
      for (const sub of [dist,pkg,publisher,deps]) rmdirSync(sub);
    }
    const alias = cli(['--live','1',root+'/alias/workspace',sdk,'--'],2);
    eq([alias.stdout,alias.stderr],['','Denied\n']);
    eq(readdirSync(work),[]);
    eq(readdirSync(empty),[]);
  } finally { for (const path of [empty,sdk,work]) rmdirSync(path); }
  const missing = cli([],2);
  eq([missing.stdout,missing.stderr],['','P=1 W=21540ms\nMockWorld\n']);
  await sleep(1);
  console.log('S7 workflow checks',assertions,'images',entries.length,'provider prompts 0');
} finally {
  for (const path of created) unlinkSync(path);
  rmdirSync(dir);
}
