/* Tests for the fixed offline launcher. The C harness supplies S5 answers
   and scans the bytes. These checks also exercise the adapter in isolation. */
import { readFileSync } from 'node:fs';
import { argv } from 'node:process';
import { openWorkflow, checkManifest, environment, prepare, supervise, span,
         requireJspi, asU32, validateRecord } from '../runtime/runner.mjs';

const dir = argv[2];
const encoder = new TextEncoder();
const decoder = new TextDecoder('utf-8', {fatal:true, ignoreBOM:true});
const bytes = s => encoder.encode(s);
const deno = typeof Deno !== 'undefined';
let assertions = 0, comparisons = 0;
function check(ok, message) {
  ++assertions;
  if (!ok) throw new Error(message);
}
function equal(a, b, why) {
  check(a === b, why + ' expected ' + b + ', got ' + String(a).slice(0, 150));
}
async function refuse(code, fn) {
  let got;
  try { await fn(); } catch (e) { got = e.code; }
  equal(got, code, 'refusal');
}
function badRecord(mem, lease, off, cap, kind, why) {
  let got;
  try { validateRecord(mem, lease, off, cap, kind); } catch (e) { got = e.code; }
  equal(got, 'BadRecord', why);
}

const artifacts = new Map();
function embedded(key) {
  const source = readFileSync(dir + '/' + key + '.mjs', 'utf8');
  const m = /^#!\/opt\/homebrew\/bin\/node --experimental-wasm-jspi\nconst wasmBase64 = '([A-Za-z0-9+/=]+)';\nconst moduleSHA384 = '([a-f0-9]{96})';\n/.exec(source);
  check(m !== null, 'one embedded module');
  return m.slice(1);
}
async function image(key) {
  if (!artifacts.has(key)) {
    const [body, hash] = embedded(key);
    const mod = await openWorkflow(body, hash);
    equal(WebAssembly.Module.imports(mod.module).map(x => x.module + '.' + x.name).join(','),
          'parley.start,parley.wait,parley.read,parley.cancel', 'private imports');
    equal(WebAssembly.Module.exports(mod.module).map(x => x.kind + ':' + x.name).join(','),
          'memory:memory,function:run', 'exports');
    check(Object.isFrozen(mod.manifest), 'frozen resource contract');
    artifacts.set(key, mod);
  }
  return artifacts.get(key);
}

function unhex(s) {
  const b = new Uint8Array(s.length / 2);
  for (let i = 0; i < b.length; ++i) b[i] = Number.parseInt(s.slice(2*i, 2*i+2), 16);
  return b;
}

/* Pair executions in the oracle's fixture order. For bothSwap on equal
   requests the two worlds differ in declaration order by construction.
   Compare the observed fields, not the spelling of the schedules. */
const paths = [
  ['thenLeft', 'leftUnit', 'applied', 1],
  ['thenRight', 'rightUnit', 'single', 1],
  ['thenAssoc', 'lSeq', 'rSeq', 4],
  ['bothLeft', 'bothL', 'single', 1],
  ['bothRight', 'bothR', 'single', 1],
  ['bothSwap', 'lPair', 'rPair', 2 * 1296],
  ['bothSwap duplicate', 'lDup', 'rDup', 2],
  ['bothAssoc', 'lTriple', 'rTriple', 3 * 1296],
  ['firstSwap', 'lSwap', 'rSwap', 1296],
  ['firstSwap pure', 'pureRace', 'pureSwap', 1],
  ['firstAssoc pure', 'pureAssocL', 'pureAssocR', 1],
  ['firstAssoc', 'lRace', 'rRace', 1296],
  ['first reorder', 'lRace', 'otherRace', 1296]
].map(([law, left, right, count]) => ({law, left, right, count, seen:0, pending:[]}));

function pathObservation(key, m, r, args) {
  for (const p of paths) {
    if (p.seen === p.count || (key !== p.left && key !== p.right)) continue;
    const observed = [m.p, m.w, r.status, r.output, r.started, r.events, r.terminals,
                      r.cancelled, r.finished, r.stamp, r.settled, r.preview, ...args];
    if (key === p.left) p.pending.push(observed);
    else {
      const left = p.pending.shift();
      check(left?.length === observed.length && left.every((x, i) => x === observed[i]),
            p.law + ' transported occurrence ' + p.seen);
      ++p.seen;
    }
  }
}

async function compare() {
  const lines = readFileSync(dir + '/cases.tsv', 'utf8').split('\n');
  equal(lines.pop(), '', 'complete oracle file');
  for (const line of lines) {
    const [key, p, w, status, starts, events, ends, stops, at, stamp, settled,
           output, preview, world, ...args] = line.split('\t');
    const where = key + ' at ' + comparisons;
    const program = await image(key);
    const m = program.manifest;
    equal(m.p, +p, where + ' P');
    equal(m.w, +w, where + ' W');
    const job = prepare(program, unhex(world), args.map(x => decoder.decode(unhex(x))));
    const r = await job.run();
    equal(r.status, +status, where + ' status');
    equal(r.output, decoder.decode(unhex(output)), where + ' output');
    equal(r.started, +starts, where + ' starts');
    equal(r.events, +events, where + ' events');
    equal(r.terminals, +ends, where + ' terminal count');
    equal(r.cancelled, +stops, where + ' cancellations');
    equal(r.finished, +at, where + ' completion');
    equal(r.stamp, +stamp, where + ' logical occurrence');
    equal(r.settled, +settled, where + ' bounded cleanup');
    equal(r.preview, decoder.decode(unhex(preview)), where + ' provisional text');
    equal(r.started, r.terminals + r.cancelled, where + ' one disposition');
    check(r.charged <= m.w && r.charged >= r.settled, where + ' time reservation');
    equal(job.live, 0, where + ' live leases');
    pathObservation(key, m, r, args);
    ++comparisons;
  }
  for (const p of paths)
    check(p.seen === p.count && !p.pending.length, p.law + ' complete');
  check(comparisons >= 1296 * 15 + 80, 'complete differential grid and focused cases');
}

const tie = bytes('turn 50 bot a 10\nturn 11 bot b 20\nturn 32 bot c 30\n' +
                  'at 50 3 okA\nat 11 3 denied\nat 32 3 broken\n');
const one = bytes('turn 1 bot a 2\nat 1 3 okA\n');
const zero = new Uint8Array(0);

async function preflight() {
  for (const key of ['promising', 'Suspending']) {
    const engine = {promising: WebAssembly.promising, Suspending: WebAssembly.Suspending};
    delete engine[key];
    await refuse('NoJspi', () => requireJspi(engine));
    const property = Object.getOwnPropertyDescriptor(WebAssembly, key);
    try {
      Object.defineProperty(WebAssembly, key, {value:undefined});
      await refuse('NoJspi', () => openWorkflow('!', 'bad'));
    } finally {
      Object.defineProperty(WebAssembly, key, property);
    }
  }
  const [body, hash] = embedded('lRace');
  await refuse('BadModule', () => openWorkflow(body, '0'.repeat(96)));
  await refuse('BadModule', () => openWorkflow('!' + body.slice(1), hash));
  const race = await image('lRace');
  const m = race.manifest;
  equal(m.p, 3, 'race P');
  equal(m.w, 20059, 'race W');
  for (const delta of [{abi:2}, {p:65}, {w:2147483648}, {w:0}, {pages:0}, {stack:0},
                       {slots:2}, {providers:8}, {entry:''}, {output:65535}, {steps:0},
                       {inputCount:65}, {eventBytes:4294967295}, {writes:2}, {unknown:true}]) {
    await refuse('BadManifest', () => checkManifest({...m, ...delta}));
  }
  const limits = environment();
  for (const [code, delta] of [
    ['NoCapacity', {locals:0}], ['NoCapacity', {storage:0}], ['NoCapacity', {memory:NaN}],
    ['UnsupportedHost', {supported:false}], ['UnsupportedDeadline', {deadline:Infinity}],
    ['NoCapacity', {memory:0}], ['NoCapacity', {slots:2}], ['NoCapacity', {stack:0}],
    ['NoCapacity', {output:65535}], ['NoCapacity', {events:0}], ['NoCapacity', {steps:0}],
    ['UnsupportedDeadline', {deadline:m.w-1}], ['UnsupportedDeadline', {supervisor:false}],
    ['Unavailable', {providers:0}], ['UnaccountedWork', {retries:1}],
    ['UnaccountedWork', {extraPrompts:1}], ['UnaccountedWork', {retries:undefined}],
  ]) {
    await refuse(code, () => prepare(race, tie, [], {...limits,...delta}));
  }
  const write = await image('edge-writes');
  await refuse('Denied', () => prepare(write, bytes('turn 1 writer a 0'), [], {...limits, writes:false}));
  const echo = await image('s5-echo');
  for (const args of [['A','A','A'], ['12345'], ['水水'], ['\ud800'], ['\udfff'], [0]]) {
    await refuse('InputLimit', () => prepare(echo, zero, args));
  }
  await refuse('InputLimit', () => prepare(race, tie, ['']));
  const max = await image('s5-maxEcho');
  await refuse('InputLimit', () => prepare(max, zero, Array(65).fill('')));
  await refuse('InputLimit', () => prepare(max, zero, ['x'.repeat(65537)]));

  const invalid = ['turn 0 bot a 0', 'turn 4294967296 bot a 0', 'turn 1 bot a -1',
    'turn 1 bot a 1\nturn 1 bot b 0', 'turn 1 bot a 0\nat 1 2 okA\nat 1 1 denied',
    'turn 1 bot a 0\nat 1 0 bot', 'turn 1 bot a 0\nat 1 1 absent',
    'turn 1 bot a 0\nat 1 0 okA\nat 1 0 noSuchValue', 'turn 1 a bot 1',
    'turn 1 bot a 0\nat 1 0 okA\nat 2 1 okA', 'turn 1 bot a 0\0',
    'turn 1 bot a 0\n' + 'at 1 0 okA\n'.repeat(8192)];
  for (const world of [...invalid.map(bytes), new Uint8Array(1048577),
                       new Uint8Array([35,0xc0,0x80])]) {
    await refuse('MockWorld', () => prepare(race, world, []));
  }
  await refuse('MockWorld', () => prepare(race, one, []).run());
  for (const n of [-1,0.5,2**32,NaN,Infinity,Number.MAX_SAFE_INTEGER,1n,null,'0'])
    await refuse('BadRecord', () => asU32(n));
  equal(asU32(2**32-1), 4294967295, 'largest u32');
  for (const [base,n] of [[-1,1],[8,1],[5,4],[2**32-1,3],[0,0.5],[NaN,1]])
    await refuse('BadRecord', () => span(8, base, n));
  span(8, 8, 0);
  span(8, 0, 8);
}

async function lifecycle() {
  const race = await image('lRace');
  const r = prepare(race, tie, []);
  const start = r.start.bind(r), wait = r.wait.bind(r), cancel = r.cancel.bind(r);
  const issued = [], cancelled = [];
  let waits = 0, reentered = false;
  r.start = (...args) => {
    const token = start(...args);
    issued.push(token);
    if (!reentered) {
      reentered = true;
      equal(r.instance.exports.run(), -1, 'Wasm reentry refused before imports');
    }
    return token;
  };
  r.wait = async () => {
    equal(issued.length, 3, 'start all ready before wait');
    ++waits;
    return wait();
  };
  r.cancel = lease => {
    if (cancelled.length === 1) {
      equal(cancel(cancelled[0]), -1, 'stopped lease probe refused during another offer');
      r.stop(r.owner(lease));
    }
    cancelled.push(lease);
    return cancel(lease);
  };
  const run = r.run();
  await refuse('Reentry', () => r.run());
  const result = await run;
  equal(waits, 1, 'one suspension');
  equal(result.output, 'Denied', 'first fault wins');
  equal(result.settled, 6, 'bounded loser cleanup');
  equal(cancelled.length, 2, 'both losers closed');
  for (const lease of cancelled) {
    equal(cancel(lease), 0, 'idempotent cancel');
    equal(r.read(lease, 0, 160), -1, 'closed read');
    equal(r.publish(lease, {kind:'terminal'}), false, 'late callback ignored');
  }
  equal(r.cancelled, 2, 'no double disposition');
  equal(r.cancel(0), -1, 'no zero lease');
  equal(r.cancel(0x7fffffff), -1, 'no forged lease');
  await refuse('Reentry', () => r.run());

  const seq = await image('s5-each');
  const table = bytes('turn 1 agent question 0\nturn 2 agent question 0\nat 1 1 success\nat 2 1 failure\n');
  const s = prepare(seq, table, ['go','go']);
  const first = s.start.bind(s);
  let old;
  s.start = (...args) => {
    const lease = first(...args);
    if (old) {
      equal(lease & 255, old & 255, 'same slot');
      check(lease > old, 'fresh finite generation');
      equal(s.read(old, 0, 0), -1, 'stale read refused');
      equal(s.publish(old, {kind:'notice'}), false, 'stale callback cannot replace result');
      equal(s.live, 1, 'new owner unaffected');
    }
    old = lease;
    return lease;
  };
  equal((await s.run()).started, 2, 'both occurrences kept');
}

async function boundaryChecks() {
  const program = await image('single');
  const race = await image('lRace');
  const owner = prepare(race, tie, []);
  const start = owner.start.bind(owner), readOwned = owner.read.bind(owner);
  const observed = [];
  let oldPrompt;
  owner.start = (desc,len,ptr) => {
    if (oldPrompt === undefined) {
      const alt = race.manifest.turns.find(x => x !== desc);
      observed.push(start(alt,len,ptr));
    } else observed.push(start(desc,len,oldPrompt));
    oldPrompt = ptr;
    observed.push(start(desc,len-1,ptr), start(desc,len,ptr+4));
    const good = start(desc,len,ptr);
    observed.push(start(desc,len,ptr));
    return good;
  };
  owner.read = (lease,off,cap) => {
    observed.push(readOwned(lease,off+4,cap), readOwned(lease,off-4,cap));
    return readOwned(lease,off,cap);
  };
  let ownerResult, ownerFailure;
  try { ownerResult = await owner.run(); } catch (e) { ownerFailure = e.code; }
  check(observed.length === 14 && observed.every(code => code === -1),
        'only the offered descriptor, prompt and buffer are eligible ' + observed);
  equal(ownerFailure, undefined, 'bad offers do not poison the current operation');
  equal(ownerResult.output, 'Denied', 'one allocation per checked call');
  const invalid = prepare(program, one, []);
  for (const fields of [[0,0,0], [-1,28,1], [1,28,1], [0xffffffff,28,0], [0,0x100000000,0]]) {
    equal(invalid.start(...fields), -1, 'bad start span');
  }
  equal(invalid.started, 0, 'no bad descriptor dispatched');
  equal(invalid.read(1,0,160), -1, 'no unissued record');
  equal(invalid.cancel(1), -1, 'no unissued cancellation');
  const measured = bytes('turn 1 bot a 0\nat 1 1 measured\n');
  const j = prepare(program, measured, []);
  const read = j.read.bind(j);
  let writes = 0;
  j.read = (token, off, cap) => {
    for (const bad of [[token+256, off, cap], [token, 0, cap], [token,-1,cap],
                       [token, off, cap-1], [token, off, cap+1], [token, 4294967295,cap]]) {
      equal(read(...bad), -1, 'bad lease or span');
    }
    equal(read(token,off,cap), 2, 'one terminal read');
    ++writes;
    equal(read(token,off,cap), -1, 'terminal is consumed');
    const mem = new DataView(j.instance.exports.memory.buffer);
    validateRecord(mem, token, off, cap, 2);
    equal(mem.getUint32(off + 68,true), 1, 'measured zero present');
    equal(mem.getBigUint64(off + 76,true), 0n, 'exact zero');
    equal(mem.getBigUint64(off + 92,true), 18446744073709551615n, 'exact max');
    equal(mem.getUint32(off + 100,true), 0, 'absent cached read');
    const fields = [[0,2], [4,0], [8,token+1], [12,0xffffffff], [16,9],
                    [20,0], [36,0xffffffff], [40,off-1], [44,1], [68,2], [108,1]];
    for (const [where,value] of fields) {
      const old = mem.getUint32(off+where,true);
      mem.setUint32(off+where, value, true);
      badRecord(mem, token, off, cap, 2, 'invalid field ' + where);
      mem.setUint32(off+where, old,true);
    }
    const old = mem.getUint8(off+160);
    mem.setUint8(off+160,0xff);
    badRecord(mem, token, off, cap, 2, 'invalid UTF-8');
    mem.setUint8(off+160,old);
    return 2;
  };
  equal((await j.run()).output, 'é\0🚲', 'NUL in measured reply');
  equal(writes, 1, 'only one terminal');

  const descMut = prepare(program, one, []);
  const startDesc = descMut.start.bind(descMut);
  descMut.start = (desc, len, ptr) => {
    const dv = new DataView(descMut.instance.exports.memory.buffer);
    dv.setUint32(desc + 8, dv.getUint32(desc + 8, true) + 1, true);
    return startDesc(desc, len, ptr);
  };
  await refuse('AdapterFailure', () => descMut.run());
  equal(descMut.started, 0, 'mutated descriptor never dispatched');

  const evProg = await image('stream');
  const evWorld = bytes('turn 1 bot a 0\nat 1 0 d1\nat 1 0 tool\nat 1 1 broken\n');
  const evRun = prepare(evProg, evWorld, []);
  const evRead = evRun.read.bind(evRun);
  let evChecks = 0;
  evRun.read = (token, off, cap) => {
    const kind = evRead(token, off, cap);
    const dv = new DataView(evRun.instance.exports.memory.buffer);
    const tag = dv.getUint32(off + 16, true);
    const mutate = (where, val, label) => {
      const prev = dv.getUint32(off + where, true);
      dv.setUint32(off + where, val, true);
      badRecord(dv, token, off, cap, kind, label);
      dv.setUint32(off + where, prev, true);
    };
    if (kind === 1 && tag === 0) {
      const prev = dv.getUint8(off + 160);
      dv.setUint8(off + 160, 0x80);
      badRecord(dv, token, off, cap, 1, 'invalid Delta UTF-8');
      dv.setUint8(off + 160, prev);
      mutate(32, 1, 'nonzero Delta tail');
      ++evChecks;
    } else if (kind === 1 && tag === 2) {
      mutate(12, 3, 'bad Tool length');
      mutate(36, 4, 'bad Tool kind');
      mutate(40, 5, 'bad Tool phase');
      mutate(44, 1, 'nonzero Tool tail');
      const prev = dv.getUint8(off + 160);
      dv.setUint8(off + 160, prev ^ 1);
      badRecord(dv, token, off, cap, 1, 'Tool payload byte mismatch');
      dv.setUint8(off + 160, prev);
      ++evChecks;
    } else if (kind === 2 && tag === 1) {
      mutate(12, 1, 'nonzero Fault length');
      mutate(24, 8, 'bad Fault tag');
      mutate(28, 0, 'bad Broken pointer');
      mutate(32, 5, 'bad Broken reason');
      mutate(36, 1, 'nonzero Fault tail');
      ++evChecks;
    }
    return kind;
  };
  equal((await evRun.run()).output, 'Transport', 'stream ended with Broken Transport');
  equal(evChecks, 3, 'Delta, Tool and Broken Fault record mutations checked');
}

async function failures() {
  const single = await image('single');
  for (const fail of [() => { throw new Error('private'); }, () => Promise.reject('private')]) {
    const task = prepare(single, one, []);
    task.dispatch = fail;
    const f = await task.run();
    equal(f.output, 'Transport', 'throw or rejection becomes typed failure');
    equal(f.status, 1, 'failure handled by Entry');
    equal(f.terminals, 1, 'no duplicate terminal');
    equal(task.live, 0, 'failed turn retired');
  }
  for (const which of ['start','wait','read','cancel']) {
    const task = prepare(await image('lRace'), tie, []);
    task[which] = which === 'wait' ? async () => { throw Error('private'); } :
                                      () => { throw Error('private'); };
    await refuse('AdapterFailure', () => task.run());
    equal(task.live, 0, 'aborted scope on ' + which);
  }
  const tear = prepare(await image('lRace'),
                       bytes('turn 1 bot a 3\nturn 2 bot b 3\n'), []);
  const startTear = tear.start.bind(tear);
  tear.start = (...args) => {
    try { return startTear(...args); }
    catch (e) {
      tear.now = tear.m.w;
      throw e;
    }
  };
  await refuse('MockWorld', () => tear.run());
  equal(tear.live, 0, 'teardown stops every live slot after retire failure');
  equal(tear.stopped.size, 2, 'both live slots recorded stopped');
  check(tear.slots.every(s => !s.lease), 'all leases cleared after teardown');
  const task = prepare(await image('lRace'), tie, []);
  for (const method of ['wait', 'read', 'start', 'cancel']) {
    const bad = prepare(await image('lRace'), tie, []);
    const healthy = bad[method].bind(bad);
    if (method === 'wait') bad.wait = async () => (await healthy()) + 2**32;
    else bad[method] = (...args) => healthy(...args) + 2**32;
    await refuse('AdapterFailure', () => bad.run());
    equal(bad.live, 0, 'invalid i32 host return ' + method);
  }
  for (const method of ['read','start','cancel']) {
    const bad = prepare(await image('lRace'), tie, []);
    bad[method] = () => Promise.reject('private synchronous import');
    await refuse('AdapterFailure', () => bad.run());
    equal(bad.live, 0, 'drained illegal promise ' + method);
  }
  const order = task.dispatch.bind(task);
  let drop;
  task.dispatch = (lease,turn) => turn.id !== 50 ? order(lease,turn) :
    new Promise((_, reject) => { drop = reject; });
  const won = await task.run();
  equal(won.output,'Denied','stalled loser cannot block completion');
  drop(new Error('late private failure'));
  await new Promise(resolve => setTimeout(resolve, 5));
  equal(task.live,0,'late rejection drained');
  equal(task.terminals,1,'late rejection does not become a terminal');
  const stalled = prepare(single, one, []);
  stalled.dispatch = () => new Promise(() => {});
  equal((await stalled.run()).output,'TimedOut','pending worker deadline');

  /* A blocked worker cannot run its own timer. Use the production supervisor. */
  const t = performance.now();
  await refuse('Expired', () => supervise(new URL('./s6-stall.mjs', import.meta.url),
                                         {world:zero,args:[]}, 700));
  check(performance.now() - t < 5000, 'stalled child terminated');
  let announced = 0;
  await refuse('Expired', () => supervise(new URL('./s6-stall.mjs', import.meta.url),
                                         {afterGrant:true}, 1500, msg => {
    equal(msg.w, 20002, 'checked budget before grant');
    ++announced;
  }));
  equal(announced, 1, 'the running child had permission before expiry');
  for (const ms of [-1,0,0.5,2147483648,NaN]) {
    await refuse('UnsupportedDeadline', () =>
      supervise(new URL('./s6-stall.mjs', import.meta.url), {}, ms));
  }
}

await preflight();
await boundaryChecks();
await lifecycle();
await failures();
await compare();
console.log((deno ? 'Deno' : 'Node') + ' S6: ' + comparisons +
            ' comparisons, 0 mismatches, 0 traps, ' + assertions + ' JS assertions, ' +
            paths.reduce((n, p) => n + p.seen, 0) + ' paired path observations');
