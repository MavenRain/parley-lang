/* Optional macOS enforcement check. Use a disposable parent directory
   and an offline SDK install. The isolated catalog test supplies an
   inert fixture value. No command receives a real credential. */
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, realpathSync, mkdirSync, writeFileSync, symlinkSync, readFileSync,
         readdirSync, unlinkSync, rmdirSync, chmodSync, rmSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import process from 'node:process';
import { sandboxArgs, codexArgs, hostRoots, openWorkflow,
         featureArgs, verifyFeatures } from '../../runtime/runner.mjs';
import { descriptor } from './fixtures.mjs';

const deno = typeof Deno !== 'undefined';
const engine = realpathSync(deno ? '/opt/homebrew/bin/deno' : '/opt/homebrew/bin/node');
const file = fileURLToPath(import.meta.url);
const [action,base,sdk] = process.argv.slice(2);
const flags = deno ? ['run','--no-config','--no-lock','--no-remote','--cached-only',
  '--no-prompt','--node-modules-dir=manual','--allow-read','--allow-sys','--allow-env',
  '--allow-run=/usr/bin/sandbox-exec'] :
  ['--experimental-wasm-jspi'];
const run = (cmd,args,cwd,env,status = 0) => {
  const result = spawnSync(cmd,args,{cwd,env,encoding:'utf8',timeout:30000,maxBuffer:131072});
  assert.equal(result.status,status,String(result.error ?? result.stderr));
  return result;
};

if (action === 'identity') {
  console.log(JSON.stringify({paths:hostRoots(base,sdk,process.argv[5]),parent:process.ppid}));
} else if (action === 'read' || action === 'write') {
  const create = path => writeFileSync(path,'test',{flag:'wx'});
  const permission = err => ['EPERM','EACCES'].includes(err.code);
  assert.throws(() => create(base+'/outside'),permission);
  assert.throws(() => create(base+'/work/link/through'),permission);
  if (action === 'write') {
    create(base+'/work/allowed');
    assert.throws(() => chmodSync(base+'/work',0o777),permission);
    assert.throws(() => rmdirSync(base+'/work'),permission);
  } else assert.throws(() => create(base+'/work/allowed'),permission);
  for (const [cmd,args] of [['/usr/bin/true',[]],[engine,['--version']]]) {
    if (deno) {
      const command = new Deno.Command(cmd,{args,clearEnv:true});
      assert.throws(() => {
        const child = command.outputSync();
        assert.fail(JSON.stringify([child.code,child.signal,child.success]));
      },e => e instanceof Deno.errors.PermissionDenied);
    } else {
      const nested = spawnSync(cmd,args,{env:{},timeout:1000});
      assert.ok(nested.error && permission(nested.error),cmd);
    }
  }
  console.log(action+' passed');
} else {
  assert.equal(action,'check');
  assert.equal(base,realpathSync(base));
  assert.equal(sdk,realpathSync(sdk));
  const dir = mkdtempSync(base+'/policy.');
  const root = dir+'/work', home = sdk+'/empty';
  const env = {HOME:home,PATH:'/usr/bin:/bin',DENO_NO_UPDATE_CHECK:'1',PI_OFFLINE:'1',
               DENO_DIR:base+'/runtime-cache'};
  async function openBuilt(path) {
    const [,body,hash] = /const wasmBase64 = '([^']+)';\nconst moduleSHA384 = '([^']+)';/
      .exec(readFileSync(path,'utf8'));
    return {image:await openWorkflow(body,hash),hash};
  }
  try {
    run('/usr/bin/true',[],dir,env);
    run(engine,['--version'],dir,env);
    assert.deepEqual(readdirSync(home),[]);
    mkdirSync(root,{mode:0o700});
    if (deno) run('/bin/ln',['-s',dir,root+'/link'],dir,env);
    else symlinkSync(dir,root+'/link');
    const cli = realpathSync('build/langc'), suite = realpathSync('test/s7/providers.lang');
    for (const mode of [0,1]) {
      const role = mode ? 'write' : 'read';
      const nested = deno ? [...flags.slice(0,-1),'--allow-run=/usr/bin/true,'+engine,
                              '--allow-write='+dir] : flags;
      const args = sandboxArgs(engine,root,mode,[...nested,file,role,dir],true);
      assert.ok(args[5].includes('(deny network*)'));
      const probe = run('/usr/bin/sandbox-exec',args,dir,env);
      assert.equal(probe.stdout,role+' passed\n');
      if (mode) unlinkSync(root+'/allowed');
      console.log(role,'profile, nested executable and symlink checks passed');
    }
    unlinkSync(root+'/link');
    const cliPath = sdk+'/bin/codex';
    const options = featureArgs(descriptor(1),root);
    const features = run('/usr/bin/sandbox-exec',sandboxArgs(cliPath,root,0,options,true),
                         dir,{...env,CODEX_HOME:home});
    const requestedOff = options.filter(v => v.startsWith('features.') && v.endsWith('=false'))
      .map(v => v.slice(9,-6));
    const enabled = features.stdout.split('\n').filter(row => {
      const [key] = row.split(/\s+/);
      return requestedOff.includes(key) && !row.endsWith('false');
    });
    console.log('Still enabled after explicit overrides',enabled.map(row => row.split(/\s+/)[0]));
    verifyFeatures(features.stdout,sandboxArgs(cliPath,root,0,[])[5]);
    console.log('Effective CLI retry, hook, agent and tool controls passed');
    const helpArgs = [...codexArgs(descriptor(1),root),'--ignore-user-config','--ignore-rules',
                      '--ephemeral','--strict-config','--help'];
    const help = run('/usr/bin/sandbox-exec',sandboxArgs(cliPath,root,0,helpArgs,true),
                     dir,{...env,CODEX_HOME:home});
    assert.match(help.stdout,/--ephemeral/);
    // piCatalog names a real catalog model, so only the missing key refuses it.
    for (const [entry,code] of [['acp','Denied'],['codex','Unavailable'],['piAgent','Unavailable'],
                                ['piCatalog','Unavailable']]) {
      const path = dir+'/'+entry+'.mjs';
      run(cli,['build',suite,'--entry',entry,'-o',path],dir,env);
      run(cli,['scan',suite,entry,path],dir,env);
      const permissions = deno ? [...flags.slice(0,-1),'--allow-run=/usr/bin/sandbox-exec,'+path] : flags;
      const result = run(engine,[...permissions,path,'--live','1',root,sdk,'--'],dir,env,2);
      assert.deepEqual([result.stdout,result.stderr],['',code+'\n']);
      if (entry === 'codex') {
        if (deno) {
          const restricted = run(engine,[...flags,path,'--live','1',root,sdk,'--'],dir,env,2);
          assert.deepEqual([restricted.stdout,restricted.stderr],['','Denied\n']);
        }
        const inherited = run(engine,[...permissions,path,'--live','1',root,sdk,'--'],
                              dir,{...env,NODE_PATH:root},2);
        assert.deepEqual([inherited.stdout,inherited.stderr],['','Denied\n']);
        // The exact relay command must reach the no-key refusal. A changed
        // command or descriptor must fail the policy check even earlier.
        const {image,hash} = await openBuilt(path);
        const offset = image.manifest.turns[0];
        const args = codexArgs(descriptor(1),root);
        const identity = run('/opt/homebrew/bin/node',[file,'identity',root,sdk,path],dir,env);
        assert.deepEqual(JSON.parse(identity.stdout),{paths:hostRoots(root,sdk,path),parent:process.pid});
        const relay = deno ? '/opt/homebrew/bin/node' : path;
        const prefix = deno ? ['--experimental-wasm-jspi',path] : [];
        const probe = {paths:hostRoots(root,sdk,path),offset,hash,cap:1,probe:true,
                       parent:process.pid,remaining:9950};
        const ready = run(relay,[...prefix,...args],dir,{...env,PARLEY_CODEX:JSON.stringify(probe)});
        assert.deepEqual(JSON.parse(ready.stdout),{ready:hash,engine:'v23.10.0'});
        assert.equal(ready.stderr,'');
        for (const [argv,extra,fault] of [[args,{},5],[[...args,'--add-dir',dir],{},4],
              [args,{offset:0},4],[args,{cap:0},4],[args,{remaining:0},1],[args,{remaining:1e9},4]]) {
          const ticket = {paths:hostRoots(root,sdk,path),offset,hash,cap:1,probe:false,
                          parent:process.pid,remaining:1450,...extra};
          const child = run(relay,[...prefix,...argv],dir,{...env,PARLEY_CODEX:JSON.stringify(ticket)});
          assert.deepEqual(JSON.parse(child.stdout),{type:'turn.failed',error:{parleyFault:fault}});
          assert.equal(child.stderr,'');
        }
        console.log('Codex single-file relay and five refusals, live prompts 0');
      }
      if (entry === 'piAgent' || entry === 'piCatalog') {
        // Probe the generated Pi child without granting a workflow. The
        // fixture value selects the local catalog. No input, network access
        // or real credential is available, even for the positive control.
        const {image,hash} = await openBuilt(path);
        const probe = {paths:hostRoots(root,sdk,path),offset:image.manifest.turns[0],
                       hash,cap:1,probe:true,parent:process.pid,
                       remaining:14950};
        const args = [...(deno ? flags.slice(0,-1) : flags),path,'--live','1',root,sdk,'--pi-child'];
        const command = sandboxArgs(engine,root,0,args,true);
        assert.ok(command[5].includes('(deny network*)'));
        const piRes = run('/usr/bin/sandbox-exec',command,root,{
          HOME:home,PATH:'/usr/bin:/bin',LANG:'en_US.UTF-8',PI_OFFLINE:'1',DENO_NO_UPDATE_CHECK:'1',
          PARLEY_PI:JSON.stringify(probe),OPENAI_API_KEY:'inert-fixture'
        });
        assert.equal(piRes.stderr,'');
        assert.deepEqual(JSON.parse(piRes.stdout),entry === 'piAgent' ?
          {type:'R',tag:1,fault:5} : {type:'R',tag:0,text:'',counts:[null,null,null,null,null]});
        console.log(entry,'Pi preflight checked with network denied, live prompts 0');
      }
      assert.deepEqual(readdirSync(root),[]);
      assert.deepEqual(readdirSync(home),[]);
      unlinkSync(path);
      console.log(entry,code,'before grant, live prompts 0');
    }
  } finally {
    rmSync(dir,{recursive:true,force:true});
  }
}
