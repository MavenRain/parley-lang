/* Parley ABI 1. This is the complete offline host. No provider, network,
   environment configuration or user-supplied host callback is loaded. */
import { openSync, closeSync, fstatSync, readSync, writeSync, constants } from 'node:fs';
import { Worker, isMainThread, parentPort, workerData } from 'node:worker_threads';
import process from 'node:process';

const MAX_TEXT = 65536, MAX_SOURCE = 1048576, MAX_DATA = 4194304;
const MAX_TIME = 0x7fffffff, MAX_STORAGE = 512 * 1024 * 1024;
const BASE = 520, HEADER = 160, DESCRIPTOR = 28;
const encode = new TextEncoder();
const decode = new TextDecoder('utf-8', {fatal:true, ignoreBOM:true});

class Refusal extends Error {
  constructor(code) {
    super(code);
    this.code = code;
  }
}

function fail(code) { throw new Refusal(code); }

export function requireJspi(engine) {
  if (typeof engine?.promising !== 'function' || typeof engine?.Suspending !== 'function')
    fail('NoJspi');
}

function integer(n, max = 0xffffffff) {
  return Number.isInteger(n) && n >= 0 && n <= max;
}

export function asU32(n) {
  if (!integer(n)) fail('BadRecord');
  return n;
}

export function span(size, off, len) {
  if (!integer(size) || !integer(off, size) || !integer(len, size - off)) fail('BadRecord');
}

function text(bytes, code = 'BadRecord') {
  try { return decode.decode(bytes); } catch { fail(code); }
}

function utf8(s, cap, code) {
  if (typeof s !== 'string' || s.length > cap || !s.isWellFormed()) fail(code);
  const bytes = encode.encode(s);
  if (bytes.length > cap) fail(code);
  return bytes;
}


const manifestFields = [
  'abi','entry','p','w','events','eventBytes','replyBytes','inputCount',
  'inputBytes','writes','pages','stack','locals','steps','size','heap','arena',
  'output','slots','providers','turns','names'
];

function valid(ok) { if (!ok) fail('BadManifest'); }

function name(s) {
  return typeof s === 'string' && /^[A-Za-z_][A-Za-z0-9_']*$/.test(s);
}

function unhex(s) {
  valid(typeof s === 'string' && s.length <= 2 * MAX_TEXT &&
        !(s.length & 1) && /^[a-f0-9]*$/.test(s));
  const bytes = new Uint8Array(s.length / 2);
  for (let i = 0; i < bytes.length; ++i)
    bytes[i] = Number.parseInt(s.slice(i * 2, i * 2 + 2), 16);
  text(bytes, 'BadManifest');
  return bytes;
}

function usageCount(s) {
  if (s === null) return null;
  valid(typeof s === 'string' && /^(0|[1-9][0-9]{0,19})$/.test(s));
  const n = BigInt(s);
  valid(n <= 18446744073709551615n);
  return n;
}

function dictionary(names) {
  const map = new Map();
  for (const row of names) {
    valid(Array.isArray(row) && name(row[0]) && !map.has(row[0]));
    const [key, type, tag, a, b] = row;
    let point;
    if (type === 'A') {
      valid(row.length === 5 && integer(tag, 2) && integer(b, 1));
      point = {type, provider:tag, model:text(unhex(a)), mode:b};
    } else if (type === 'P') {
      valid(row.length === 3);
      point = {type, prompt:text(unhex(tag))};
    } else if (type === 'E') {
      valid(integer(tag, 2));
      if (tag === 2) {
        valid(row.length === 5 && integer(a, 3) && integer(b, 4));
        point = {type, tag, kind:a, phase:b};
      } else {
        valid(row.length === 4);
        point = {type, tag, bytes:unhex(a)};
      }
    } else {
      valid(type === 'R' && integer(tag, 1));
      if (tag) {
        valid(integer(a, 7) && (a === 7 ? row.length === 5 && integer(b, 4) : row.length === 4));
        point = {type, tag, fault:a, reason:b};
      } else {
        valid(row.length === 9);
        point = {type, tag, bytes:unhex(a), counts:row.slice(4).map(usageCount)};
      }
    }
    map.set(key, point);
  }
  return map;
}

export function checkManifest(m) {
  valid(m && typeof m === 'object' && Object.keys(m).length === manifestFields.length &&
        manifestFields.every(k => Object.hasOwn(m, k)));
  for (const k of manifestFields) {
    if (k !== 'entry' && k !== 'names' && k !== 'turns') valid(integer(m[k]));
  }
  valid(m.abi === 1 && name(m.entry) && m.output === MAX_TEXT &&
        m.inputCount <= 64 && m.inputBytes <= MAX_TEXT && m.writes <= 1 &&
        m.p <= 64 && m.slots === m.p && m.providers < 8 &&
        m.w >= 20002 + m.inputCount * (1 + m.inputBytes) + 3 * m.p && m.w <= MAX_TIME &&
        m.events <= 4096 * m.p && m.eventBytes <= m.events * MAX_TEXT &&
        m.replyBytes <= m.p * MAX_TEXT && m.eventBytes + m.replyBytes <= MAX_STORAGE);
  valid(m.pages >= 1 && m.pages <= 512 && m.stack >= 6 && m.stack <= 128 &&
        m.locals > 4 && m.locals <= 8192 && m.steps >= 1 && m.steps <= 20000000 &&
        m.size >= BASE && m.size <= MAX_DATA && !(m.size & 3) &&
        m.heap === 4 * Math.ceil((m.size + m.inputCount * m.inputBytes) / 4) &&
        !(m.arena & 3) && m.pages === Math.ceil((m.heap + m.arena) / 65536));
  valid(Array.isArray(m.turns) && m.turns.length <= 4096 && Array.isArray(m.names) &&
        !!m.providers === !!m.p && !!m.turns.length === !!m.p && (m.p || !m.writes));
  let end = BASE;
  for (const off of m.turns) {
    valid(integer(off, m.size - DESCRIPTOR) && !(off & 3) && off >= end);
    end = off + DESCRIPTOR;
  }
  return dictionary(m.names);
}

const images = new WeakMap();

export async function openWorkflow(body, hash) {
  requireJspi(globalThis.WebAssembly);
  let module, data;
  try {
    if (typeof body !== 'string' || body.length > 22369624 ||
        typeof hash !== 'string' || !/^[a-f0-9]{96}$/.test(hash)) fail('BadModule');
    const raw = atob(body);
    if (!raw.length || raw.length > 16777216 || btoa(raw) !== body) fail('BadModule');
    const bytes = new Uint8Array(raw.length);
    for (let i = 0; i < raw.length; ++i) bytes[i] = raw.charCodeAt(i);
    const digest = new Uint8Array(await crypto.subtle.digest('SHA-384', bytes));
    const hex = Array.from(digest, b => b.toString(16).padStart(2, '0')).join('');
    if (hex !== hash || !WebAssembly.validate(bytes)) fail('BadModule');
    module = await WebAssembly.compile(bytes);
    const inputs = WebAssembly.Module.imports(module);
    const outputs = WebAssembly.Module.exports(module);
    if (inputs.length !== 4 || outputs.length !== 2 ||
        inputs.some((x, i) => x.module !== 'parley' || x.kind !== 'function' ||
                    x.name !== ['start','wait','read','cancel'][i]) ||
        outputs[0].name !== 'memory' || outputs[0].kind !== 'memory' ||
        outputs[1].name !== 'run' || outputs[1].kind !== 'function') fail('BadModule');
    data = WebAssembly.Module.customSections(module, 'parley.workflow');
  } catch { fail('BadModule'); }
  valid(data.length === 1 && data[0].byteLength <= MAX_DATA);
  const json = text(new Uint8Array(data[0]), 'BadManifest');
  let manifest;
  try { manifest = JSON.parse(json); } catch { fail('BadManifest'); }
  const names = checkManifest(manifest);
  valid(JSON.stringify(manifest) === json);
  manifest.names.forEach(Object.freeze);
  Object.freeze(manifest.names);
  Object.freeze(manifest.turns);
  const image = Object.freeze({module, manifest:Object.freeze(manifest)});
  images.set(image, names);
  return image;
}


function word(mem, p) {
  span(mem.byteLength, p, 4);
  return mem.getUint32(p, true);
}

function put(mem, p, n) {
  span(mem.byteLength, p, 4);
  mem.setUint32(p, asU32(n), true);
}

function slice(mem, p, n) {
  span(mem.byteLength, p, n);
  return new Uint8Array(mem.buffer, mem.byteOffset + p, n);
}

function record(ok) { if (!ok) fail('BadRecord'); }

function checkLease(lease) {
  asU32(lease);
  const slot = lease & 255, generation = lease >>> 8;
  record(slot >= 1 && slot <= 64 && generation >= 1 && generation <= 64);
}

function fixed(mem, ptr, len, upper) {
  record(!(ptr & 3) && ptr >= BASE);
  span(upper, ptr, len);
  span(mem.byteLength, ptr, len);
}

function readText(mem, ptr, end) {
  if (ptr < BASE) record(ptr >= 8 && ptr % 8 === 0);
  else fixed(mem, ptr, 8, end);
  const len = word(mem, ptr), data = word(mem, ptr + 4);
  record(len <= MAX_TEXT && data >= BASE);
  span(end, data, len);
  return text(slice(mem, data, len));
}

/* Each delivery has a separate 160-byte header. All pointers in the
   record are absolute and must name precisely the indicated subobject.
   A missing counter uses a zero tag, a null pointer and a zero payload. */
export function validateRecord(mem, lease, off, cap, kind) {
  checkLease(lease);
  record(mem instanceof DataView && !(off & 3) && integer(cap, HEADER + MAX_TEXT) &&
         cap >= HEADER && (kind === 1 || kind === 2));
  span(mem.byteLength, off, cap);
  const get = n => word(mem, off + n);
  const length = get(12), tag = get(16);
  record(get(0) === 1 && get(4) === kind && get(8) === lease &&
         length <= cap - HEADER && get(20) === off + 24);
  function field(p) {
    record(get(p) === length && get(p+4) === off + HEADER);
    text(slice(mem, off + HEADER, length));
  }
  let tail = 0;
  if (kind === 1) {
    record(tag <= 2);
    if (tag === 2) {
      record(length === 2 && get(24) === 0 && get(28) === off + 36 && get(32) === off + 40 &&
             get(36) <= 3 && get(40) <= 4 && mem.getUint8(off + HEADER) === get(36) &&
             mem.getUint8(off + HEADER + 1) === get(40));
      tail = 44;
    } else {
      field(24);
      tail = 32;
    }
  } else if (tag === 1) {
    record(!length && get(24) <= 7);
    if (get(24) === 7) {
      record(get(28) === off + 32 && get(32) <= 4);
      tail = 36;
    } else tail = 28;
  } else {
    record(!tag && get(24) === 0 && get(28) === off + 36 && get(32) === off + 44 &&
           get(44) === 0);
    field(36);
    for (let i = 0; i < 5; ++i) {
      const p = 68 + 16*i;
      record(get(48 + 4*i) === off + p && get(p) <= 1);
      if (get(p)) record(get(p+4) === off + p + 8);
      else record(!get(p+4) && mem.getBigUint64(off + p + 8, true) === 0n);
    }
    tail = 148;
  }
  for (; tail < HEADER; tail += 4) record(!get(tail));
}

function copyRecord(mem, lease, off, cap, kind, v) {
  const tool = kind === 1 && v.tag === 2;
  const length = tool ? 2 : v.bytes?.length ?? 0;
  record(length <= cap - HEADER);
  slice(mem, off, HEADER).fill(0);
  const set = (p, n) => put(mem, off+p, n);
  set(0, 1);
  set(4, kind);
  set(8, lease);
  set(12, length);
  set(16, v.tag);
  set(20, off+24);
  function field(p) {
    set(p, length);
    set(p+4, off + HEADER);
    slice(mem, off + HEADER, length).set(v.bytes);
  }
  if (tool) {
    set(28, off+36);
    set(32, off+40);
    set(36, v.kind);
    set(40, v.phase);
    mem.setUint8(off + HEADER, v.kind);
    mem.setUint8(off + HEADER + 1, v.phase);
  } else if (kind === 1) field(24);
  else if (v.tag === 1) {
    set(24, v.fault);
    if (v.fault === 7) {
      set(28, off+32);
      set(32, v.reason);
    }
  } else {
    set(28, off+36);
    set(32, off+44);
    field(36);
    for (let i = 0; i < 5; ++i) {
      const p = 68 + 16*i;
      set(48 + 4*i, off + p);
      if (v.counts[i] !== null) {
        set(p, 1);
        set(p+4, off + p + 8);
        mem.setBigUint64(off + p + 8, v.counts[i], true);
      }
    }
  }
  validateRecord(mem, lease, off, cap, kind);
}


function worldCheck(ok) { if (!ok) fail('MockWorld'); }

function number(s) {
  worldCheck(typeof s === 'string' && /^[0-9]+$/.test(s));
  const n = Number(s);
  worldCheck(integer(n));
  return n;
}

/* Parse the whole batch before opening a cursor, including unused turns,
   duplicate terminals and rows which will arrive after cancellation. */
function schedule(world, names) {
  worldCheck(world instanceof Uint8Array && world.byteLength <= MAX_SOURCE && !world.includes(0));
  const source = text(world, 'MockWorld');
  const turns = new Map();
  let rows = 0;
  for (let start = 0; start < source.length;) {
    let end = source.indexOf('\n', start);
    if (end < 0) end = source.length;
    let line = source.slice(start, end);
    start = end + 1;
    const comment = line.indexOf('#');
    if (comment >= 0) line = line.slice(0, comment);
    const w = line.split(/[ \t\r]+/, 8).filter(Boolean);
    if (!w.length) continue;
    worldCheck(++rows <= 8192 && w.length >= 2);
    const id = number(w[1]);
    worldCheck(id !== 0);
    if (w[0] === 'turn') {
      worldCheck(w.length === 5 && !turns.has(id) && turns.size < 64);
      const agent = names.get(w[2]), prompt = names.get(w[3]);
      worldCheck(agent?.type === 'A' && prompt?.type === 'P');
      turns.set(id, {id, agent, prompt:prompt.prompt, cleanup:number(w[4]), rows:[], used:false});
    } else {
      const turn = turns.get(id);
      worldCheck(w[0] === 'at' && turn && w.length === 4);
      const offset = number(w[2]);
      const point = names.get(w[3]);
      worldCheck((point?.type === 'R' || point?.type === 'E') &&
                 (!turn.rows.length || turn.rows.at(-1).offset <= offset));
      turn.rows.push({offset, point});
    }
  }
  return Array.from(turns.values());
}

const isDeno = typeof Deno !== 'undefined';

export function environment() {
  return {
    supported:isDeno ? Deno.version.deno === '2.9.8' : process.version === 'v23.10.0',
    memory:512 * 65536, slots:64, locals:8192, stack:128, steps:20000000,
    events:64 * 4096, storage:MAX_STORAGE, output:MAX_TEXT, deadline:MAX_TIME,
    supervisor:typeof Worker === 'function' && typeof performance?.now === 'function',
    providers:7, writes:true, extraPrompts:0, retries:0
  };
}

function preflight(m, args, caps) {
  if (caps.supported !== true) fail('UnsupportedHost');
  if (caps.supervisor !== true || !integer(caps.deadline, MAX_TIME) ||
      caps.deadline < m.w) fail('UnsupportedDeadline');
  if (caps.retries !== 0 || caps.extraPrompts !== 0) fail('UnaccountedWork');
  if (!integer(caps.providers, 7) || (m.providers & caps.providers) !== m.providers)
    fail('Unavailable');
  if (m.writes && caps.writes !== true) fail('Denied');
  const need = {memory:m.pages * 65536, slots:m.p, stack:m.stack, locals:m.locals,
                steps:m.steps, events:m.events, output:m.output, storage:m.eventBytes+m.replyBytes};
  for (const key of Object.keys(need)) {
    if (!integer(caps[key]) || need[key] > caps[key]) fail('NoCapacity');
  }
  if (!Array.isArray(args) || args.length > m.inputCount) fail('InputLimit');
  return Array.from(args, s => utf8(s, m.inputBytes, 'InputLimit'));
}

function descriptor(mem, m, off) {
  fixed(mem, off, DESCRIPTOR, m.size);
  const flags = word(mem, off), provider = (flags >> 8) & 255, mode = flags >>> 16;
  const modelPtr = word(mem, off+4);
  const turn = word(mem, off+8), reply = word(mem, off+12);
  const bytes = word(mem, off+16), count = word(mem, off+20), grace = word(mem, off+24);
  valid((flags & 255) === 1 && provider <= 2 && mode <= m.writes &&
        (m.providers & (1 << provider)) && modelPtr >= BASE && modelPtr + 8 <= off &&
        turn > 0 && turn + grace + count + 2 <= m.w - 20002 - m.inputCount * (1 + m.inputBytes) &&
        reply <= MAX_TEXT && reply <= m.replyBytes && bytes <= MAX_TEXT &&
        count <= 4096 && count <= m.events && bytes * count <= m.eventBytes);
  const model = readText(mem, modelPtr, off);
  return {provider, mode, model, turn, reply, bytes, count, grace};
}

function checkDescriptors(mem, m) {
  const table = new Map();
  let providers = 0, writes = 0;
  for (const off of m.turns) {
    const d = descriptor(mem, m, off);
    providers |= 1 << d.provider;
    writes |= d.mode;
    table.set(off, d);
  }
  valid(providers === m.providers && writes === m.writes);
  return table;
}

function owned(lease, slot) {
  return integer(lease) && lease !== 0 && slot?.lease === lease;
}

function fault(code, reason) {
  return {type:'R', tag:1, fault:code, reason};
}

function room(size) {
  try { return new Uint8Array(size); } catch { fail('NoCapacity'); }
}


/* One instance, one execution, one private table. A generation never
   wraps because P bounds the total number of successful starts. The
   adapter never enters the instance. Only wait can suspend Wasm. */
class Execution {
  #offer = null;

  constructor(image, turns, args) {
    this.m = image.manifest;
    const m = this.m;
    this.turns = turns;
    this.started = this.events = this.terminals = this.cancelled = this.live = 0;
    this.usedEvents = this.usedReplies = this.usedBytes = 0;
    this.now = this.finished = this.stamp = this.settled = this.inputCost = 0;
    this.used = this.active = false;
    this.preview = '';
    this.lastEnd = m.heap;
    this.chosen = null;
    this.slots = Array.from({length:m.slots}, () => ({generation:0, lease:0}));
    this.stopped = new Set();
    this.provisional = room(m.eventBytes);
    this.out = room(m.output);
    this.frame = room((m.locals + m.stack) * 4);
    const sync = (method, args) => {
      if (!this.active || this.#offer) return -1;
      this.#offer = {method, args};
      try {
        const code = this[method](...args);
        if (!this.#offer && integer(code, MAX_TIME)) return code;
        Promise.resolve(code).catch(() => {});
      } catch (err) { this.error ??= err; }
      finally { this.#offer = null; }
      return -1;
    };
    const host = {
      start:(a,b,c) => sync('start', [a,b,c]),
      wait:new WebAssembly.Suspending(async () => {
        if (!this.active || this.#offer) return -1;
        this.#offer = {method:'wait', args:[]};
        try {
          const code = await this.wait();
          const chosen = this.chosen;
          if (this.#offer || !chosen || !integer(code, MAX_TIME) ||
              code !== 2 * chosen.lease + Number(chosen.terminal)) return -1;
          return code;
        } catch (err) { this.error ??= err; return -1; }
        finally { this.#offer = null; }
      }),
      read:(a,b,c) => sync('read', [a,b,c]),
      cancel:a => sync('cancel', [a])
    };
    try {
      this.instance = new WebAssembly.Instance(image.module, {parley:host});
      this.enter = WebAssembly.promising(this.instance.exports.run);
      this.mem = new DataView(this.instance.exports.memory.buffer);
    } catch { fail('NoCapacity'); }
    const mem = this.mem;
    valid(mem.byteLength === m.pages * 65536 && !word(mem, 0) && !word(mem, 4));
    this.table = checkDescriptors(mem, m);
    put(mem, 4, args.length);
    let offset = m.size;
    args.forEach((bytes, i) => {
      span(m.heap, offset, bytes.length);
      put(mem, 8 + 8*i, bytes.length);
      put(mem, 12 + 8*i, offset);
      slice(mem, offset, bytes.length).set(bytes);
      this.inputCost += bytes.length + 1;
      offset += bytes.length;
    });
  }

  /* Check the exact offer, even if another pointer is also a valid
     descriptor or an aligned span in this instance. A rejected probe
     must leave the offer available for its rightful caller. */
  #claim(method, ...args) {
    const offer = this.#offer;
    if (!offer || offer.method !== method || offer.args.length !== args.length ||
        args.some((n, i) => n !== offer.args[i])) return false;
    this.#offer = null;
    return true;
  }

  owner(lease) {
    if (!integer(lease)) return null;
    const slot = this.slots[(lease & 255) - 1];
    return owned(lease, slot) ? slot : null;
  }

  dispatch(lease, turn) {
    if (this.owner(lease)?.turn !== turn) fail('AdapterFailure');
    return turn;
  }

  publish(lease, turn) {
    const slot = this.owner(lease);
    if (!this.active || !slot || slot.ready || slot.turn !== turn) return false;
    slot.ready = true;
    return true;
  }

  broken(lease) {
    const slot = this.owner(lease);
    if (this.active && slot && !slot.ready) {
      slot.failed = true;
      slot.ready = true;
    }
  }

  start(off, len, ptr) {
    if (!this.active || !this.#claim('start', off, len, ptr) ||
        len !== DESCRIPTOR || !this.table.has(off)) return -1;
    const m = this.m, mem = this.mem, d = this.table.get(off);
    const end = m.heap + m.arena;
    let prompt;
    try {
      const now = descriptor(mem, m, off);
      if (Object.keys(d).some(k => now[k] !== d[k])) return -1;
      fixed(mem, ptr, 8, end);
      if (ptr < m.heap || word(mem, ptr) !== 0) return -1;
      prompt = readText(mem, word(mem, ptr + 4), end);
    } catch { return -1; }
    const bytes = d.bytes * d.count;
    const index = this.slots.findIndex(s => !s.lease);
    if (index < 0 || this.started >= m.p || d.turn > m.w - this.now ||
        d.count > m.events - this.usedEvents || d.reply > m.replyBytes - this.usedReplies ||
        bytes > m.eventBytes - this.usedBytes) return -1;
    const turn = this.turns.find(t => !t.used && t.prompt === prompt &&
      t.agent.provider === d.provider && t.agent.mode === d.mode && t.agent.model === d.model);
    if (!turn) fail('MockWorld');
    const slot = this.slots[index];
    if (slot.generation >= m.p) return -1;
    const lease = (++slot.generation) * 256 + index + 1;
    turn.used = true;
    Object.assign(slot, {lease, turn, d, start:this.now, at:0, ready:false, failed:false,
                         used:0, preview:this.provisional.subarray(this.usedBytes, this.usedBytes+bytes)});
    ++this.started;
    ++this.live;
    this.usedEvents += d.count;
    this.usedReplies += d.reply;
    this.usedBytes += bytes;
    /* Attach the rejection handler in this turn, before a loser can
       close or its slot be reused. No provider string becomes a Fault. */
    try {
      const pending = this.dispatch(lease, turn);
      Promise.resolve(pending).then(
        () => this.publish(lease, turn), () => this.broken(lease)
      ).catch(() => this.broken(lease));
    } catch { this.broken(lease); }
    return lease;
  }

  async wait() {
    if (!this.active || !this.#claim('wait') || this.chosen || !this.live) return -1;
    await Promise.resolve();
    let next, at;
    for (const s of this.slots) {
      if (!s.lease) continue;
      const row = s.ready && s.turn.rows[s.at];
      const offset = s.failed ? 0 : row && row.offset < s.d.turn ? row.offset : s.d.turn;
      const time = s.start + offset;
      if (!next || time < at || (time === at && s.turn.id < next.turn.id)) {
        next = s;
        at = time;
      }
    }
    if (!next || at < this.now || at > this.m.w) return -1;
    this.now = at;
    const row = next.turn.rows[next.at];
    const d = next.d;
    let point, stop = false;
    if (next.failed) point = fault(7, 0);
    else if (!next.ready || !row || row.offset >= d.turn) {
      point = fault(1);
      stop = true;
    } else {
      point = row.point;
      const bytes = point.bytes?.length ?? (point.type === 'E' ? 2 : 0);
      if (point.type === 'E' ? next.at >= d.count || bytes > d.bytes : bytes > d.reply) {
        point = fault(2);
        stop = true;
      }
    }
    const terminal = point.type === 'R';
    this.chosen = {lease:next.lease, point, terminal, stop};
    return 2 * next.lease + Number(terminal);
  }


  retire(s, stop) {
    const grace = stop ? Math.min(s.d.grace, s.turn.cleanup) : 0;
    const settled = this.now + grace;
    if (this.chosen?.lease === s.lease) this.chosen = null;
    s.lease = 0;
    --this.live;
    if (settled > this.m.w) fail('AdapterFailure');
    this.settled = Math.max(this.settled, settled);
  }

  read(lease, off, cap) {
    if (!this.#claim('read', lease, off, cap)) return -1;
    const s = this.owner(lease), pending = this.chosen;
    if (!this.active || !s || pending?.lease !== lease || !integer(off) ||
        (off & 3) || off < this.lastEnd || off > this.m.heap + this.m.arena ||
        cap !== HEADER + (pending.terminal ? s.d.reply : s.d.bytes) ||
        cap > this.m.heap + this.m.arena - off) return -1;
    const {point, terminal, stop} = pending;
    const kind = terminal ? 2 : 1;
    copyRecord(this.mem, lease, off, cap, kind, point);
    this.lastEnd = off + cap;
    this.chosen = null;
    if (terminal) {
      this.finished = this.now;
      this.stamp = s.turn.id;
      this.preview = text(s.preview.subarray(0, s.used));
      ++this.terminals;
      this.retire(s, stop);
    } else {
      if (point.tag !== 2) {
        if (point.tag === 1) s.used = 0;
        span(s.preview.length, s.used, point.bytes.length);
        s.preview.set(point.bytes, s.used);
        s.used += point.bytes.length;
      }
      ++s.at;
      ++this.events;
    }
    return kind;
  }

  cancel(lease) {
    if (this.stopped.has(lease)) {
      if (this.#offer && !this.#claim('cancel', lease)) return -1;
      return 0;
    }
    if (!this.#claim('cancel', lease)) return -1;
    const slot = this.owner(lease);
    if (!this.active || !slot) return -1;
    this.stop(slot);
    return 0;
  }

  stop(s) {
    this.stopped.add(s.lease);
    ++this.cancelled;
    this.retire(s, true);
  }

  result(ptr) {
    const m = this.m, mem = this.mem, end = m.heap + m.arena;
    fixed(mem, ptr, 12, end);
    record(ptr >= m.heap && !word(mem, ptr));
    const textPtr = word(mem, ptr + 4), statusPtr = word(mem, ptr + 8);
    fixed(mem, statusPtr, 4, end);
    const status = word(mem, statusPtr);
    record(status <= 1);
    const output = readText(mem, textPtr, end);
    const written = encode.encodeInto(output, this.out);
    record(written.read === output.length);
    const charged = this.settled + 2 + this.inputCost + 2 * this.started + this.events +
                    Math.ceil(m.steps / 1000);
    record(charged <= m.w && !this.live && this.terminals + this.cancelled === this.started);
    return {status, output, charged, started:this.started, events:this.events,
            terminals:this.terminals, cancelled:this.cancelled, preview:this.preview,
            finished:this.finished, stamp:this.stamp, settled:this.settled};
  }

  async run() {
    if (this.used) fail('Reentry');
    this.used = this.active = true;
    let first = null;
    try {
      const ptr = await this.enter();
      if (ptr < 0 || this.error) {
        if (this.error instanceof Refusal && this.error.code === 'MockWorld') throw this.error;
        fail('AdapterFailure');
      }
      return this.result(ptr);
    } catch (err) {
      first = err instanceof Refusal ? err : new Refusal('AdapterFailure');
      throw first;
    } finally {
      this.active = false;
      let teardown = null;
      for (const s of this.slots) {
        if (!s.lease) continue;
        try { this.stop(s); }
        catch (err) {
          teardown ??= err instanceof Refusal ? err : new Refusal('AdapterFailure');
          if (this.chosen?.lease === s.lease) this.chosen = null;
          if (s.lease) {
            this.stopped.add(s.lease);
            ++this.cancelled;
            s.lease = 0;
            --this.live;
          }
        }
      }
      if (!first && teardown) throw teardown;
    }
  }
}

export function prepare(image, world, args, caps = environment()) {
  requireJspi(globalThis.WebAssembly);
  const dict = images.get(image);
  valid(dict);
  const inputs = preflight(image.manifest, args, caps);
  const turns = schedule(world, dict);
  return new Execution(image, turns, inputs);
}


/* Only the parent touches the filesystem and output descriptors.
   This is a bounded regular input, never a pipe or provider command. */
function worldFile(path) {
  if (typeof path !== 'string' || !path.length) fail('MockWorld');
  let fd;
  try {
    fd = openSync(path, constants.O_RDONLY | constants.O_NONBLOCK | constants.O_NOFOLLOW);
    const file = fstatSync(fd);
    worldCheck(file.isFile() && integer(file.size, MAX_SOURCE));
    const bytes = room(file.size);
    let n = 0;
    while (n < bytes.length) {
      const count = readSync(fd, bytes, n, bytes.length - n, null);
      worldCheck(count > 0);
      n += count;
    }
    worldCheck(readSync(fd, new Uint8Array(1), 0, 1, null) === 0);
    return bytes;
  } catch (err) {
    if (err instanceof Refusal) throw err;
    if (err?.code === 'ERR_ACCESS_DENIED' || err?.code === 'EACCES' ||
        err?.name === 'NotCapable') fail('Denied');
    fail('MockWorld');
  } finally {
    if (fd !== undefined) closeSync(fd);
  }
}

function write(fd, bytes) {
  let n = 0;
  while (n < bytes.length) {
    let count;
    try { count = writeSync(fd, bytes, n, bytes.length - n); }
    catch { fail('OutputFailure'); }
    if (!count) fail('OutputFailure');
    n += count;
  }
}

function safeCode(err) {
  return err instanceof Refusal ? err.code : 'AdapterFailure';
}

/* The parent has no Wasm activation or adapter callback. Its timer
   still runs when the execution worker blocks. Check the absolute
   cutoff again when a delayed timer and a response are both ready. */
export function supervise(url, request, ms, announce) {
  if (!integer(ms, MAX_TIME) || !ms) fail('UnsupportedDeadline');
  const end = performance.now() + ms;
  return new Promise((resolve, reject) => {
    let worker, started = false, closed = false;
    const timer = setTimeout(() => finish('Expired'), ms);
    function finish(code, result) {
      if (closed) return;
      closed = true;
      clearTimeout(timer);
      if (worker) {
        try {
          worker.unref?.();
          Promise.resolve(worker.terminate()).catch(() => {});
        } catch { code = code || 'AdapterFailure'; }
      }
      if (code) reject(new Refusal(code));
      else resolve(result);
    }
    try {
      worker = new Worker(url, {workerData:request});
      worker.on('error', () => finish('AdapterFailure'));
      worker.on('exit', () => finish('AdapterFailure'));
      worker.on('message', message => {
        if (closed) return;
        if (performance.now() >= end) return finish('Expired');
        try {
          if (message.error) return finish(message.error);
          if (!started && message.ready) {
            if (!announce) return finish('AdapterFailure');
            announce(message);
            if (performance.now() >= end) return finish('Expired');
            started = true;
            worker.postMessage('run');
          } else if (started && message.done) finish(null, message);
          else finish('AdapterFailure');
        } catch (err) { finish(safeCode(err)); }
      });
    } catch { finish('UnsupportedHost'); }
  });
}

async function executeWorker() {
  try {
    const image = await openWorkflow(wasmBase64, moduleSHA384);
    const job = prepare(image, workerData.world, workerData.args);
    const {p, w} = image.manifest;
    const permission = new Promise(resolve => parentPort.once('message', resolve));
    parentPort.postMessage({ready:true, p, w, hash:moduleSHA384});
    if (await permission !== 'run') fail('AdapterFailure');
    const result = await job.run();
    parentPort.postMessage({done:true, output:result.output, status:result.status});
  } catch (err) { parentPort.postMessage({error:safeCode(err)}); }
}

async function launch() {
  const start = performance.now();
  const image = await openWorkflow(wasmBase64, moduleSHA384);
  const m = image.manifest;
  const argv = isDeno ? Deno.args : process.argv.slice(2);
  const mocked = argv[0] === '--mock';
  const args = argv.slice(mocked ? 2 : Number(argv[0] === '--'));
  preflight(m, args, environment());
  const world = mocked ? worldFile(argv[1]) : new Uint8Array(0);
  const output = room(m.output);
  /* Keep a final 100 ms for worker shutdown and the bounded output.
     Host support assumes responsive I/O and supervisor scheduling. */
  const ms = m.w - Math.ceil(performance.now() - start) - 100;
  if (ms <= 0) fail('Expired');
  const result = await supervise(new URL(import.meta.url), {world, args}, ms, msg => {
    valid(msg.p === m.p && msg.w === m.w && msg.hash === moduleSHA384);
    write(2, encode.encode('P=' + m.p + ' W=' + m.w + 'ms\n'));
  });
  record(integer(result.status, 1) && typeof result.output === 'string');
  const written = encode.encodeInto(result.output, output);
  record(written.read === result.output.length);
  if (performance.now() - start >= m.w) fail('Expired');
  write(1, output.subarray(0, written.written));
  return result.status;
}

if (typeof wasmBase64 !== 'undefined') {
  if (!isMainThread) await executeWorker();
  else {
    try { process.exitCode = await launch(); }
    catch (err) {
      const code = safeCode(err);
      try { write(2, encode.encode(code + '\n')); } catch {}
      process.exitCode = ['Expired','AdapterFailure','BadRecord','OutputFailure'].includes(code) ? 3 : 2;
    }
  }
}
