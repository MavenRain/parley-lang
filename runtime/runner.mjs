/* Parley ABI 1. The default and --mock paths never open a provider.
   Only an explicit capped live invocation can select the SDK host. */
import { openSync, closeSync, fstatSync, readSync, writeSync, write as fsWrite, constants,
         realpathSync, lstatSync, opendirSync, accessSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { createHash } from 'node:crypto';
import { AsyncLocalStorage } from 'node:async_hooks';
import { fileURLToPath, pathToFileURL } from 'node:url';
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
  const serial = !!m && Object.hasOwn(m,'sessionBytes');
  valid(m && typeof m === 'object' && Object.keys(m).length === manifestFields.length + Number(serial) &&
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
  if (serial) valid(m.p >= 2 && m.sessionBytes === m.p * MAX_TEXT + m.replyBytes &&
                    m.eventBytes + m.replyBytes + m.sessionBytes <= MAX_STORAGE);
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
const NODE_VERSION = 'v23.10.0', DENO_VERSION = '2.9.8';
const CODEX_NATIVE = {
  version:'codex-cli 0.177.4',
  size:287628112n,
  digest:'6d04966587a2a8e4673cb93d1e2ea42c750b272b30abfa03c69e70a32012dd53'
};
const sandbox = '/usr/bin/sandbox-exec';

export function environment() {
  return {
    supported:isDeno ? Deno.version.deno === DENO_VERSION : process.version === NODE_VERSION,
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
                steps:m.steps, events:m.events, output:m.output,
                storage:m.eventBytes+m.replyBytes+(m.sessionBytes ?? 0)};
  for (const key of Object.keys(need)) {
    if (!integer(caps[key]) || need[key] > caps[key]) fail('NoCapacity');
  }
  if (!Array.isArray(args) || args.length > m.inputCount) fail('InputLimit');
  return Array.from(args, s => utf8(s, m.inputBytes, 'InputLimit'));
}

function descriptor(mem, m, off) {
  fixed(mem, off, DESCRIPTOR, m.size);
  const flags = word(mem,off), provider = (flags >>> 8) & 255, mode = (flags >>> 16) & 255;
  const version = flags & 255, limit = flags >>> 24;
  valid((version === 1 && !limit) ||
        (version === 2 && !!m.sessionBytes && limit >= 2 && limit <= m.p));
  const fuel = limit || 1;
  const modelPtr = word(mem, off+4);
  const turn = word(mem, off+8), reply = word(mem, off+12);
  const bytes = word(mem, off+16), count = word(mem, off+20), grace = word(mem, off+24);
  valid(provider <= 2 && mode <= m.writes &&
        (m.providers & (1 << provider)) && modelPtr >= BASE && modelPtr + 8 <= off &&
        turn > 0 && fuel * (turn + grace + count + 2) <= m.w - 20002 - m.inputCount * (1 + m.inputBytes) &&
        reply <= MAX_TEXT && fuel * reply <= m.replyBytes && bytes <= MAX_TEXT &&
        count <= 4096 && fuel * count <= m.events && fuel * bytes * count <= m.eventBytes);
  const model = readText(mem, modelPtr, off);
  return {provider, mode, model, turn, reply, bytes, count, grace, fuel};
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
  valid([...table.values()].some(d => d.fuel > 1) === !!m.sessionBytes);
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


/* ABI 1 ordinals follow domain/domain.lang. Only these codes can cross
   the boundary. Never stringify an SDK exception, its cause or stderr. */
const faultNames = ['Refused','TimedOut','Over','Limited','Denied','Unavailable','Cancelled'];
const reasons = ['Transport','MalformedReply','LostSession','ProcessExit','UnknownReason'];

function providerFault(code) {
  const tag = faultNames.indexOf(code);
  if (tag >= 0) return fault(tag);
  const reason = reasons.indexOf(code);
  return fault(7, reason >= 0 ? reason : 4);
}

function classifyCode(code) {
  switch (code) {
  case 'content_filter': case 'refusal': case 'refused': return 'Refused';
  case 408: case 504: case 'TimeoutError': case 'ETIMEDOUT': return 'TimedOut';
  case 413: case 'context_length_exceeded': case 'max_tokens': return 'Over';
  case 429: case 'rate_limit_exceeded': case 'insufficient_quota': return 'Limited';
  case 401: case 403: case -32000: case 'invalid_api_key': case 'permission_denied':
  case 'NotCapable': case 'ERR_ACCESS_DENIED': case 'EACCES': case 'EPERM': return 'Denied';
  case 404: case 503: case 'model_not_found': case 'ENOENT':
  case 'ERR_MODULE_NOT_FOUND': case 'MODULE_NOT_FOUND': return 'Unavailable';
  case -32800: case 'ABORT_ERR': case 'AbortError': case 'cancelled': return 'Cancelled';
  case -32002: case 'session_not_found': case 'thread_not_found': return 'LostSession';
  case -32700: case -32600: case -32602: case 'invalid_response':
  case 'SyntaxError': return 'MalformedReply';
  case 'process_exit': return 'ProcessExit';
  case 'EPIPE': case 'ECONNREFUSED': case 'ENOTFOUND': case 'ECONNRESET':
  case 'EHOSTUNREACH': case 'transport_error': case 'UND_ERR_SOCKET': return 'Transport';
  default: return null;
  }
}

function classify(error) {
  try {
    if (error instanceof Refusal) return error.code;
    for (const candidate of [error?.code, error?.status, error?.statusCode, error?.name]) {
      if (candidate == null) continue;
      const mapped = classifyCode(candidate);
      if (mapped) return mapped;
    }
    return 'UnknownReason';
  } catch { return 'UnknownReason'; }
}

function replyCheck(ok) { if (!ok) fail('MalformedReply'); }
function permitted(ok) { if (!ok) fail('Denied'); }
function object(value) { return value !== null && typeof value === 'object' && !Array.isArray(value); }
function bounded(ok) { if (!ok) fail('Over'); }

const noCounts = () => [null,null,null,null,null];
function countsOf(usage, keys) {
  if (usage == null) return keys.map(() => null);
  replyCheck(object(usage));
  return keys.map(key => {
    const n = Object.hasOwn(usage,key) ? usage[key] : null;
    if (n == null) return null;
    replyCheck(Number.isSafeInteger(n) && n >= 0);
    return BigInt(n);
  });
}

function checkedBytes(value, limit) {
  if (value instanceof Uint8Array) {
    bounded(value.length <= limit);
    text(value,'MalformedReply');
    return new Uint8Array(value);
  }
  replyCheck(typeof value === 'string');
  bounded(value.length <= limit);
  replyCheck(value.isWellFormed());
  const buf = room(Math.min(limit, value.length * 3));
  const {read,written} = encode.encodeInto(value,buf);
  bounded(read === value.length);
  return buf.subarray(0,written);
}

/* SDK strings are complete scalars. A byte stream may split a scalar.
   A partial scalar alone costs no notice. Flush at every text boundary. */
class DeltaReader {
  constructor(turn) {
    this.turn = turn;
    this.decoder = new TextDecoder('utf-8',{fatal:true,ignoreBOM:true});
  }
  push(value) {
    const limit = this.turn.d.bytes;
    if (value instanceof Uint8Array) {
      bounded(value.length <= limit);
      let decoded;
      try { decoded = this.decoder.decode(value,{stream:true}); }
      catch { fail('MalformedReply'); }
      if (value.length && !decoded.length) return;
      value = decoded;
    } else this.flush();
    const bytes = checkedBytes(value,limit);
    this.turn.notice({type:'E',tag:0,bytes});
    return bytes;
  }
  flush() {
    try { replyCheck(this.decoder.decode() === ''); }
    catch { fail('MalformedReply'); }
  }
}

const FRAME_BYTES = 1 << 20, MAX_FRAMES = 8192, WIRE_BYTES = 16 << 20;

/* Decode complete NDJSON frames before the SDK can replace invalid text
   or buffer an open line. UTF-8 validity alone misses JSON lone escapes. */
function frameObject(buf) {
  let data;
  try { data = JSON.parse(text(buf,'MalformedReply')); }
  catch { fail('MalformedReply'); }
  replyCheck(object(data));
  let remaining = 65536;
  function visit(v,depth) {
    bounded(depth <= 64 && --remaining >= 0);
    if (typeof v === 'string') replyCheck(v.isWellFormed());
    else if (v && typeof v === 'object') {
      for (const k of Object.keys(v)) {
        replyCheck(k.isWellFormed());
        visit(v[k],depth+1);
      }
    }
  }
  visit(data,0);
  return data;
}

async function* lines(chunks, limit = FRAME_BYTES) {
  bounded(integer(limit,FRAME_BYTES) && limit > 0);
  const buf = room(limit);
  let at = 0, left = WIRE_BYTES, frames = MAX_FRAMES, emptyChunks = 0;
  for await (const chunk of chunks) {
    replyCheck(chunk instanceof Uint8Array);
    if (!chunk.length) {
      bounded(++emptyChunks <= MAX_FRAMES);
      continue;
    }
    bounded(chunk.length <= left);
    left -= chunk.length;
    for (let start = 0; start < chunk.length;) {
      const newline = chunk.indexOf(10,start);
      const end = newline < 0 ? chunk.length : newline;
      bounded(end-start <= limit-at);
      buf.set(chunk.subarray(start,end),at);
      at += end-start;
      if (newline < 0) break;
      bounded(--frames >= 0);
      yield buf.subarray(0,at);
      at = 0;
      start = end+1;
    }
  }
  replyCheck(at === 0);
}

export async function* readFrames(chunks, limit = FRAME_BYTES) {
  for await (const line of lines(chunks,limit)) yield frameObject(line);
}

/* Real packages live under one explicitly chosen, trusted installation.
   Never search for code relative to the workspace, prompt or model. */
const pins = [
  ['@agentclientprotocol/sdk','2.15.0','dist/v1/stable/acp.js',
   'bd17565488968800959f924d4ec1b58ea7687e696b767167fc58a57baba08621',
   [['dist/v1/stable/bindings.js',
     '9c383d7157b548461133b35f8da9847cdb11cf57ad9bb0a11e69b80f4d819433']]],
  ['@openai/codex-sdk','0.177.4','dist/index.js',
   'c6907f5caa7f74871b1e60c73150518614e7dbe4f33de40dc14d4418a7838511',[]],
  ['@earendil-works/pi-coding-agent','1.10.0','dist/index.js',
   'f3613e52d6c59b3dab0cce11218b30c2a798596bb118f223e50aa7525d857d32',
   [['dist/core/sdk.js',
     '3a7c93000e0f84b4e6c8460dfdc3aab0f823bd6490cc1cf36183e5677feffb18']]]
];

export function checkedRoot(path) {
  try {
    permitted(typeof path === 'string' && path.isWellFormed() && path.length <= 1024 &&
              path.startsWith('/') && path.length > 1 && !path.endsWith('/') &&
              !/[\x00-\x1f\x7f]/.test(path) && realpathSync(path) === path);
    const st = lstatSync(path,{bigint:true});
    permitted(st.isDirectory() && !st.isSymbolicLink());
    return Object.freeze({path,dev:String(st.dev),ino:String(st.ino)});
  } catch { fail('Denied'); }
}

/* The operator chooses an existing private directory. Confirm object
   identity again before every dispatch. The approved roots, launcher,
   SDK install and their ancestors must remain under operator control. */
function privateEmpty(path) {
  const st = lstatSync(path);
  permitted((st.mode & 0o077) === 0 && st.uid === process.getuid());
  const dir = opendirSync(path,{bufferSize:1});
  try { permitted(dir.readSync() === null); }
  finally { dir.closeSync(); }
}

function identity(path) {
  const st = lstatSync(path,{bigint:true});
  permitted(st.isFile() && !st.isSymbolicLink() && realpathSync(path) === path);
  return {path,dev:String(st.dev),ino:String(st.ino),time:String(st.ctimeNs)};
}

function sameFile(a,b) {
  return a.path === b.path && a.dev === b.dev && a.ino === b.ino &&
         a.time === b.time && a.digest === b.digest;
}

/* Deno and Node report different timestamp precision. Compare ctime
   only across the local read. Transfer device, inode and content hash. */
function fingerprint(path,opts = {}) {
  let fd;
  try {
    const initial = identity(path);
    fd = openSync(path,constants.O_RDONLY | constants.O_NOFOLLOW | constants.O_NONBLOCK);
    const st = fstatSync(fd,{bigint:true});
    permitted(st.isFile() && String(st.dev) === initial.dev && String(st.ino) === initial.ino);
    if (opts.size !== undefined) {
      if ((opts.executable && !(st.mode & 0o111n)) || st.size !== opts.size) fail('Unavailable');
    } else permitted(st.size > 0n && st.size <= (opts.max ?? 24n*1024n*1024n));
    const hash = createHash('sha256');
    let left = Number(st.size);
    const buf = room(Math.min(FRAME_BYTES,left));
    while (left) {
      const n = readSync(fd,buf,0,Math.min(buf.length,left),null);
      permitted(n > 0);
      hash.update(buf.subarray(0,n));
      left -= n;
    }
    permitted(!readSync(fd,buf,0,1,null) && sameFile(initial,identity(path)));
    return {path,dev:initial.dev,ino:initial.ino,digest:hash.digest('hex')};
  } finally { if (fd !== undefined) closeSync(fd); }
}

async function fingerprintAsync(path,opts = {},isCancelled = null) {
  let fd;
  try {
    const initial = identity(path);
    fd = openSync(path,constants.O_RDONLY | constants.O_NOFOLLOW | constants.O_NONBLOCK);
    const st = fstatSync(fd,{bigint:true});
    permitted(st.isFile() && String(st.dev) === initial.dev && String(st.ino) === initial.ino);
    if (opts.size !== undefined) {
      if ((opts.executable && !(st.mode & 0o111n)) || st.size !== opts.size) fail('Unavailable');
    } else permitted(st.size > 0n && st.size <= (opts.max ?? 24n*1024n*1024n));
    const hash = createHash('sha256');
    let left = Number(st.size), sinceYield = 0;
    const buf = room(Math.min(FRAME_BYTES,left));
    while (left) {
      if (isCancelled?.()) fail('Cancelled');
      const n = readSync(fd,buf,0,Math.min(buf.length,left),null);
      permitted(n > 0);
      hash.update(buf.subarray(0,n));
      left -= n;
      sinceYield += n;
      if (left && sinceYield >= 4 * FRAME_BYTES) {
        sinceYield = 0;
        await new Promise(resolve => setTimeout(resolve,0));
      }
    }
    if (isCancelled?.()) fail('Cancelled');
    permitted(!readSync(fd,buf,0,1,null) && sameFile(initial,identity(path)));
    return {path,dev:initial.dev,ino:initial.ino,digest:hash.digest('hex')};
  } finally { if (fd !== undefined) closeSync(fd); }
}

function readRegularFile(path,max,failCode) {
  if (typeof path !== 'string' || !path.length) fail(failCode);
  let fd;
  try {
    fd = openSync(path,constants.O_RDONLY | constants.O_NONBLOCK | constants.O_NOFOLLOW);
    const file = fstatSync(fd);
    if (!file.isFile() || !integer(file.size,max)) fail(failCode);
    const bytes = room(file.size);
    let n = 0;
    while (n < bytes.length) {
      const count = readSync(fd,bytes,n,bytes.length-n,null);
      if (!(count > 0)) fail(failCode);
      n += count;
    }
    if (readSync(fd,new Uint8Array(1),0,1,null) !== 0) fail(failCode);
    return bytes;
  } catch (err) {
    if (err instanceof Refusal) throw err;
    if (err?.code === 'ERR_ACCESS_DENIED' || err?.code === 'EACCES' ||
        err?.name === 'NotCapable') fail('Denied');
    fail(failCode);
  } finally {
    if (fd !== undefined) closeSync(fd);
  }
}

/* APFS firmlinks give one directory a second canonical spelling under
   the data volume, such as /System/Volumes/Data/Users for /Users. The
   string nesting checks below need one spelling, so refuse the alias.
   Deno may grant reads only on the named paths, so ancestors are not
   inspected. Identity checks still separate the three directories. */
function firmlinkAlias(path) {
  return (path.normalize().toLowerCase()+'/').startsWith('/system/volumes/');
}

export function hostRoots(workspace,installation,file) {
  try {
    const root = checkedRoot(workspace), sdk = checkedRoot(installation);
    const home = checkedRoot(installation+'/empty'), self = fingerprint(file);
    const contains = (base,path) => (path.normalize().toLowerCase()+'/')
      .startsWith(base.normalize().toLowerCase()+'/');
    const same = (a,b) => a.dev === b.dev && a.ino === b.ino;
    permitted(![workspace,installation,file].some(firmlinkAlias) &&
              !contains(workspace,installation) && !contains(installation,workspace) &&
              !contains(workspace,file) && !same(sdk,root) && !same(home,root));
    privateEmpty(home.path);
    return {root,sdk,home,self};
  } catch { fail('Denied'); }
}

export function recheck(paths,mode) {
  try {
    permitted(integer(mode,1));
    const now = hostRoots(paths.root.path,paths.sdk.path,paths.self.path);
    for (const key of ['root','sdk','home','self']) permitted(sameFile(now[key],paths[key]));
    if (mode) privateEmpty(paths.root.path);
  } catch { fail('Denied'); }
}

function checkedJsonFile(path) {
  if (realpathSync(path) !== path) fail('Denied');
  return readRegularFile(path,MAX_SOURCE,'Unavailable');
}

function checkedDigestFile(path,digest) {
  if (realpathSync(path) !== path) fail('Denied');
  if (fingerprint(path).digest !== digest) fail('Unavailable');
}

export async function installedProvider(index,root) {
  requireJspi(globalThis.WebAssembly);
  if (!environment().supported) fail('UnsupportedHost');
  if (!integer(index,2)) fail('Unavailable');
  const [name,version,entry,digest,extras] = pins[index];
  const base = checkedRoot(root).path+'/node_modules/'+name+'/';
  try {
    const manifest = JSON.parse(text(checkedJsonFile(base+'package.json')));
    if (manifest.name !== name || manifest.version !== version) fail('Unavailable');
    const path = base+entry;
    checkedDigestFile(path,digest);
    for (const [rel,sha] of extras) checkedDigestFile(base+rel,sha);
    const sdk = await import(pathToFileURL(path).href);
    return {name,version,sdk};
  } catch (e) {
    if (classify(e) === 'Denied') fail('Denied');
    fail('Unavailable');
  }
}

export function invocation(argv,prompts) {
  if (argv[0] !== '--live') {
    const mock = argv[0] === '--mock';
    return {worldPath:mock ? argv[1] : null,args:argv.slice(mock ? 2 : Number(argv[0] === '--'))};
  }
  const [,value,workspace,installation,separator] = argv;
  if (typeof value !== 'string' || value.length > 2 || /[^0-9]/.test(value) ||
      !value.length || value[0] === '0' || Number(value) > 64 || Number(value) < prompts)
    fail('UnaccountedWork');
  permitted(separator === '--');
  return {worldPath:null,args:argv.slice(5),live:{cap:Number(value),workspace,installation}};
}

function modelId(s) {
  return typeof s === 'string' && s.length >= 1 && s.length <= 128 &&
    /^[A-Za-z0-9]/.test(s) && !/[^A-Za-z0-9._-]/.test(s);
}

const isolatedPi = new WeakMap();
export function checkSite(d, site) {
  permitted(integer(d.provider,2) && integer(d.mode,1) && modelId(d.model));
  if (d.fuel > 1) {
    permitted(integer(d.fuel,64) && d.provider === 2 && !d.mode);
    /* Both pipes have a cumulative cap. JSON can expand a control byte
       to six bytes. Reserve the framing and all five u64 counts too. */
    const records = d.fuel * (d.count+2);
    if (records > MAX_FRAMES || d.fuel * (6 * MAX_TEXT+256) > WIRE_BYTES ||
        256 * records + 6 * d.fuel * (d.reply+d.count*d.bytes) > WIRE_BYTES)
      fail('NoCapacity');
  }
  if (isolatedPi.has(site)) {
    permitted(isolatedPi.get(site) === d && d.provider === 2 && !d.mode);
    return;
  }
  const [name,version] = pins[d.provider];
  if (!site?.sdk || site.name !== name || site.version !== version) fail('Unavailable');
  if (site.retries !== 0 || site.extraPrompts !== 0) fail('UnaccountedWork');
  permitted(site.sandbox === d.mode && typeof site.root === 'string' && site.root.startsWith('/'));
  const {sdk} = site;
  if (d.provider === 0) {
    if (sdk.PROTOCOL_VERSION !== 1 || typeof sdk.ClientApp !== 'function' ||
        typeof sdk.ndJsonStream !== 'function') fail('Unavailable');
    const p = site.acpPolicy;
    permitted(p && p.root === site.root && p.mode === d.mode && p.model === d.model &&
              p.retries === 0 && p.extraPrompts === 0 && p.extensions === false);
  } else if (d.provider === 1) {
    if (typeof sdk.Codex !== 'function') fail('Unavailable');
  } else {
    permitted(d.mode === 0);
    if (typeof sdk.createAgentSession !== 'function' ||
        typeof sdk.DefaultResourceLoader !== 'function' ||
        typeof sdk.ModelRuntime?.create !== 'function' ||
        typeof sdk.SettingsManager?.inMemory !== 'function' ||
        typeof sdk.SessionManager?.inMemory !== 'function') fail('Unavailable');
  }
}

function drain(fn) {
  try { return Promise.resolve(fn()).catch(() => {}); }
  catch { return Promise.resolve(); }
}

// timeOrigin puts independent monotonic clocks on the same time scale.
function instant() { return performance.timeOrigin + performance.now(); }

export function remainingTime(cutoff,max,now = instant()) {
  const remaining = Math.floor(cutoff-now);
  if (!Number.isFinite(remaining) || remaining < 1 || !integer(max,MAX_TIME) || !max)
    fail('TimedOut');
  return Math.min(max,remaining);
}

/* Cleanup has one deadline. Drain every rejection, including a late
   open or an action still pending when the forced stop runs. */
function releaseResources(cleanup,force,ms,confirmed,drained) {
  let forced = false, cleanFailed = false;
  const stopAll = () => {
    if (forced) return;
    forced = true;
    for (const stop of force) void drain(stop);
  };
  // Cancellation and an exceptional turn do not confirm that the
  // provider has stopped. Keep this fact even after retiring a slot.
  const pending = (async () => {
    while (cleanup.length) {
      try { await cleanup.pop()(); }
      catch { confirmed = false; cleanFailed = true; }
    }
    return confirmed;
  })();
  const retire = () => {
    while (cleanup.length) void drain(cleanup.pop());
    stopAll();
    drained(false);
  };
  // A zero grace still lets cleanup that is already settled confirm in
  // LIFO order. Those microtasks run before the zero-delay timer.
  const grace = setTimeout(retire,ms);
  pending.then(confirmed => {
    clearTimeout(grace);
    if (cleanFailed) stopAll();
    drained(confirmed);
  });
}

/* A provider callback keeps the generation that created it, including
   asynchronous work which resumes during another prompt. */
const piContext = new AsyncLocalStorage();
// A repeated handle, including one returned by a late open, must not
// acquire a second subscription or register a second disposer.
const piSessions = new WeakSet();

class SerialPi {
  constructor(d,site) {
    this.d = d;
    this.site = site;
    this.cleanup = [];
    this.force = [];
    this.history = [];
    this.count = 0;
  }
  onClose(fn,force) {
    if (this.closing) {
      void drain(fn);
      if (force) void drain(force);
    } else {
      this.cleanup.push(fn);
      if (force) this.force.push(force);
    }
  }
  run(io,fn) {
    permitted(!this.closing && !this.current && !this.failed &&
              this.d === io.d && ++this.count <= this.d.fuel);
    this.current = io;
    return piContext.run(io,fn);
  }
  end(io,success) {
    if (this.current !== io) return;
    this.current = null;
    this.failed = !success;
    this.until = instant()+this.d.grace;
  }
  close() {
    if (this.closed) return this.closed;
    this.closing = true;
    this.history.length = 0;
    const ms = Math.max(0,Math.floor((this.until ?? instant())-instant()));
    this.closed = new Promise(resolve =>
      releaseResources(this.cleanup,this.force,ms,!this.failed,resolve));
    return this.closed;
  }
}

/* The first terminal fixes the result before any cancellation callback.
   Keep cleanup separate from delivery so it cannot reorder race winners.
   Register every resource immediately, even after a late async open. */
export function providerTurn(d, prompt, site, deliver, owner = null) {
  const controller = new AbortController();
  const until = Math.min(instant()+d.turn,site?.cutoff ?? Infinity,owner?.turnDeadline ?? Infinity);
  const deadline = until-performance.timeOrigin;
  const cleanup = [], force = [];
  let resolve, drained, timer, ended = false, opened = false, sent = false, count = 0, steps = 0;
  const done = new Promise(r => { resolve = r; });
  const closed = new Promise(r => { drained = r; });

  function finish(result) {
    if (ended) return;
    ended = true;
    clearTimeout(timer);
    if (performance.now() >= deadline) result = providerFault('TimedOut');
    owner?.end(io,result.tag === 0);
    resolve(result);
    if (result.tag === 1) controller.abort();
    releaseResources(cleanup,force,d.grace,(!sent && !opened) || result.tag === 0,drained);
  }
  const reject = code => finish(providerFault(code));
  function active() {
    if (!ended && performance.now() >= deadline) reject('TimedOut');
    return !ended;
  }
  function alive() {
    if (!active()) fail('Cancelled');
  }
  const io = {
    d, prompt, until, signal:controller.signal, active, alive, reject,
    started() { return sent; },
    start() {
      alive();
      permitted(!sent);
      sent = true;
    },
    onClose(close, stop) {
      if (ended) {
        void drain(close);
        if (stop) void drain(stop);
      } else {
        cleanup.push(close);
        if (stop) force.push(stop);
      }
    },
    onCancel(fn) {
      if (controller.signal.aborted) void drain(fn);
      else controller.signal.addEventListener('abort',() => { void drain(fn); },{once:true});
    },
    callback(fn) {
      if (!active()) return;
      try { bounded(++steps <= MAX_FRAMES); fn(); }
      catch (e) { reject(classify(e)); }
    },
    notice(point) {
      alive();
      replyCheck(sent);
      bounded(++count <= d.count && (point.tag === 2 ? 2 : point.bytes.length) <= d.bytes);
      deliver(point);
    },
    reply(value, counts = noCounts()) {
      alive();
      replyCheck(sent);
      const bytes = checkedBytes(value,d.reply);
      finish({type:'R',tag:0,bytes,counts});
    }
  };
  function checkTime() {
    if (active()) timer = setTimeout(checkTime,Math.ceil(deadline-performance.now()));
  }
  timer = setTimeout(checkTime,Math.max(0,Math.ceil(deadline-performance.now())));
  async function run() {
    remainingTime(until,d.turn);
    checkSite(d,site);
    if (site.paths && !isolatedPi.has(site)) recheck(site.paths,d.mode);
    opened = true;
    if (d.fuel > 1) {
      permitted(owner instanceof SerialPi && owner.site === site && d.provider === 2 && !d.mode);
      await owner.run(io,() => isolatedPi.has(site) ?
        piSerialProcess(site,io,owner) : piTurn(io,site,owner));
    } else if (isolatedPi.has(site)) await piProcess(site,io);
    else if (d.provider === 0) await antigravity(io,site);
    else if (d.provider === 1) await codexTurn(io,site);
    else await piTurn(io,site);
    if (!ended) reject('MalformedReply');
  }
  run().catch(e => reject(classify(e)));
  return {done,closed,cancel:() => reject('Cancelled')};
}

function tool(io, kind, phase) {
  io.notice({type:'E',tag:2,kind,phase});
}

function toolKind(name) {
  switch (name) {
  case 'read': case 'search': case 'grep': case 'find': case 'ls':
  case 'web_search': case 'fetch': return 0;
  case 'write': case 'edit': case 'file_change': case 'delete': case 'move': return 1;
  case 'command_execution': case 'bash': case 'execute': return 2;
  default: return 3;
  }
}

function phase(status, fallback) {
  switch (status) {
  case 'pending': return 0;
  case 'in_progress': return fallback === 0 ? 0 : 1;
  case 'completed': case 'succeeded': return 2;
  case 'failed': case 'declined': case 'cancelled': return 3;
  case undefined: case null: return fallback;
  default: return 4;
  }
}

export function acpTransport(sdk,p) {
  const {stdin,stdout} = p.child;
  const rawLines = lines(stdout,FRAME_BYTES-1);
  let failed, closing = false;
  const failure = new Promise(resolve => { failed = resolve; });
  const input = new ReadableStream({
    async pull(controller) {
      try {
        const {done,value} = await rawLines.next();
        if (done) {
          if (!closing) {
            p.check?.();
            failed('ProcessExit');
          }
          controller.close();
        } else {
          frameObject(value);
          const out = room(value.length+1);
          out.set(value);
          out[value.length] = 10;
          controller.enqueue(out);
        }
      } catch (e) {
        failed(classify(e));
        controller.error(new Refusal('Transport'));
      }
    },
    cancel() { void drain(() => rawLines.return()); }
  });
  const output = new WritableStream({
    write(data) {
      bounded(data instanceof Uint8Array && data.length <= FRAME_BYTES);
      return new Promise((resolve,reject) => stdin.write(data,err => {
        if (!err) return resolve();
        failed('Transport');
        reject(new Refusal('Transport'));
      }));
    },
    close() { stdin.end(); }
  });
  return {
    stream:sdk.ndJsonStream(output,input,{maxMessageBytes:FRAME_BYTES}),failure,
    async close() {
      closing = true;
      if (!stdin.writableEnded) stdin.end();
      const status = await p.exit;
      p.check?.();
      permitted(status === 0);
    },
    force:p.forceKill ?? p.stop
  };
}

async function antigravity(io, site) {
  const {ClientApp,PROTOCOL_VERSION} = site.sdk;
  const app = new ClientApp();
  const reader = new DeltaReader(io);
  const final = room(io.d.reply), tools = new Map();
  let sessionId, at = 0;
  app.onRequest('session/request_permission', () => {
    io.reject('Denied');
    return {outcome:{outcome:'cancelled'}};
  });
  app.onNotification('session/update', context => io.callback(() => {
    const data = context?.params;
    if (!sessionId || data?.sessionId !== sessionId) fail('LostSession');
    const u = data.update;
    replyCheck(typeof u?.sessionUpdate === 'string');
    switch (u.sessionUpdate) {
    case 'agent_message_chunk': {
      replyCheck(io.started() && u.content?.type === 'text');
      const chunk = reader.push(u.content.text);
      if (chunk) {
        bounded(chunk.length <= final.length-at);
        final.set(chunk,at);
        at += chunk.length;
      }
      break;
    }
    case 'tool_call': case 'tool_call_update': {
      reader.flush();
      const begin = u.sessionUpdate === 'tool_call';
      replyCheck(io.started() && typeof u.toolCallId === 'string' && u.toolCallId.length <= 256);
      const kind = u.kind == null ? tools.get(u.toolCallId) ?? 3 : toolKind(u.kind);
      tool(io,kind,phase(u.status,begin ? 0 : 1));
      tools.set(u.toolCallId,kind);
      break;
    }
    case 'config_option_update': case 'current_mode_update':
      fail('Denied');
      break;
    case 'agent_thought_chunk': case 'user_message_chunk': case 'usage_update':
    case 'available_commands_update': case 'session_info_update': case 'plan': break;
    default: fail('MalformedReply');
    }
  }));
  const transport = site.connect(io.until);
  io.onClose(() => transport.close(),() => transport.force());
  if (transport.failure)
    transport.failure.then(code => io.reject(code),() => io.reject('Transport'));
  const cx = app.connect(transport.stream);
  const options = {cancellationSignal:io.signal,stopWaitingOnCancel:true};
  io.onClose(() => cx.close());
  const init = await cx.agent.request('initialize',{
    protocolVersion:PROTOCOL_VERSION,clientInfo:{name:'parley',version:'1'},clientCapabilities:{}
  },options);
  io.alive();
  permitted(init?.protocolVersion === 1 && init.agentCapabilities?.sessionCapabilities?.close);
  const session = await cx.agent.request('session/new',{cwd:site.root,mcpServers:[]},options);
  if (typeof session?.sessionId !== 'string' || !session.sessionId || session.sessionId.length > 1024)
    fail('LostSession');
  sessionId = session.sessionId;
  io.onClose(() => cx.agent.request('session/close',{sessionId}));
  io.alive();
  // Absent options cannot verify the model. Present options must be well formed.
  permitted(session.configOptions != null);
  replyCheck(Array.isArray(session.configOptions) && session.configOptions.every(object));
  const models = session.configOptions.filter(o => o.category === 'model');
  permitted(models.length === 1 && models[0].currentValue === io.d.model);
  io.onCancel(() => cx.agent.notify('session/cancel',{sessionId}));
  io.start();
  const result = await cx.agent.request('session/prompt',{
    sessionId,prompt:[{type:'text',text:io.prompt}]
  },options);
  io.alive();
  reader.flush();
  switch (result?.stopReason) {
  case 'end_turn': io.reply(final.subarray(0,at)); break;
  case 'max_tokens': fail('Over'); break;
  case 'max_turn_requests': fail('Limited'); break;
  case 'refusal': fail('Refused'); break;
  case 'cancelled': fail('Cancelled'); break;
  default: fail('MalformedReply');
  }
}

const codexKeys = ['input_tokens','output_tokens','cached_input_tokens',
                   'cache_write_input_tokens','reasoning_output_tokens'];

const restrictedFeatures = [
  'unbounded_connection_retries','api_key_model_discovery','shell_tool','shell_snapshot',
  'unified_exec_tty','code_mode_host','multi_agent','multi_agent_v2','apps','plugins',
  'remote_plugin','plugin_sharing','hooks','memories','daemon_auto_start','daemon_updates',
  'workspace_dependencies','skill_mcp_dependency_install','browser_use','browser_use_external',
  'computer_use','image_generation','goals','system_proxy_fallback','tool_suggest','unified_exec'
];

function codexOptions(turn) {
  return {
    project_doc_max_bytes:0,web_search:'disabled',analytics:{enabled:false},
    check_for_update_on_startup:false,
    features:Object.fromEntries(restrictedFeatures.map(k => [k,false])),
    sandbox_workspace_write:{exclude_tmpdir_env_var:true,exclude_slash_tmp:true,
                             writable_roots:[],network_access:false},
    model_provider:'parley',
    model_providers:{parley:{name:'OpenAI',wire_api:'responses',requires_openai_auth:true,
      base_url:'https://api.openai.com/v1',
      supports_websockets:false,request_max_retries:0,stream_max_retries:0,
      stream_idle_timeout_ms:turn}}
  };
}

/* The profile is fixed. No string supplied by a program or operator is
   evaluated as part of a profile, a shell command or a config key. */
const readProfile = '(version 1)(allow default)(deny file-write*)(deny process-fork)' +
  '(deny process-exec)(allow process-exec (literal (param "PROGRAM")))' +
  '(deny network-inbound)(deny network-bind)';
const writeProfile = readProfile + '(allow file-write* (subpath (param "WORKSPACE")))' +
  '(deny file-write-mode (literal (param "WORKSPACE")))' +
  '(deny file-write-unlink (literal (param "WORKSPACE")))';

export function sandboxArgs(path,root,mode,args,offline = false) {
  permitted(integer(mode,1));
  return ['-D','PROGRAM='+path,'-D','WORKSPACE='+root,'-p',
          (mode ? writeProfile : readProfile)+(offline ? '(deny network*)' : ''),path,...args];
}

export function acpCommand() {
  return ['acp','--sandbox','--disable-telemetry','--include-default-customizations=false'];
}

/* Rebuild the small, fixed subset of SDK argv we accept. Always launch
   from this list after a full comparison, never from user input. */
export function codexArgs(d,root) {
  permitted(d.provider === 1 && integer(d.mode,1) && modelId(d.model));
  const args = ['exec','--experimental-json'];
  function flatten(options,prefix) {
    for (const [key,value] of Object.entries(options)) {
      const path = prefix + key;
      if (object(value)) flatten(value,path+'.');
      else args.push('--config',path+'='+JSON.stringify(value));
    }
  }
  flatten(codexOptions(d.turn),'');
  args.push('--model',d.model,'--sandbox',d.mode ? 'workspace-write' : 'read-only',
            '--cd',root,'--skip-git-repo-check',
            '--config','sandbox_workspace_write.network_access=false',
            '--config','web_search="disabled"','--config','approval_policy="never"');
  return args;
}

export function featureArgs(d,root) {
  const args = codexArgs(d,root), flags = [];
  for (let i = 2; i < args.length; ++i)
    if (args[i] === '--config') flags.push('--config',args[++i]);
  return [...flags,'features','list'];
}

/* In 0.177.4 unified_exec and daemon_updates can remain enabled.
   Require shell tools and daemon startup off in all cases. Both
   executor paths also require the process restrictions above. */
export function verifyFeatures(report,profile) {
  const seen = new Set();
  for (const line of report.split('\n')) {
    const [key,state,value,...rest] = line.trim().split(/\s+/);
    if (!restrictedFeatures.includes(key)) continue;
    permitted(!seen.has(key) && !rest.length && (state === 'stable' || state === 'deprecated'));
    const blockedByHost = (key === 'unified_exec' || key === 'daemon_updates') &&
      (profile === readProfile || profile === writeProfile);
    permitted(value === 'false' || (value === 'true' && blockedByHost));
    seen.add(key);
  }
  permitted(seen.size === restrictedFeatures.length);
}

/* A bounded, one-way relay precedes SDK 0.177.4's line reader. Discard
   stderr at spawn. A success is provisional through EOF and exit. */
export async function codexFrames(stream,exit,send,check = () => {},fatalCheck = check) {
  let completed;
  for await (const event of readFrames(stream)) {
    replyCheck(!completed);
    const {type,item} = event;
    switch (type) {
    case 'thread.started':
      replyCheck(typeof event.thread_id === 'string' && event.thread_id.length <= 1024);
      await send({type,thread_id:event.thread_id});
      break;
    case 'turn.started': await send({type}); break;
    case 'item.started': case 'item.updated': case 'item.completed':
      switch (item?.type) {
      case 'agent_message':
        replyCheck(typeof item.text === 'string');
        bounded(item.text.length <= MAX_TEXT);
        await send({type,item:{type:item.type,text:item.text}});
        break;
      case 'command_execution': case 'file_change': case 'web_search': case 'mcp_tool_call':
        await send({type,item:{type:item.type,status:item.status}});
        break;
      case 'error': case 'reasoning': case 'todo_list': break;
      default: fail('MalformedReply');
      }
      break;
    case 'error': case 'turn.failed': fail(classify(event.error ?? event)); break;
    case 'turn.completed': {
      const values = countsOf(event.usage,codexKeys);
      const usage = {};
      values.forEach((v,i) => { if (v !== null) usage[codexKeys[i]] = Number(v); });
      completed = {type,usage,parleyCacheWriteAbsent:values[3] === null};
      break;
    }
    default: fail('MalformedReply');
    }
  }
  // A watchdog, spawn or stdout fault outranks the exit status; stdin
  // EPIPE is checked before forwarding a provisional success.
  const status = await exit;
  fatalCheck();
  if (status !== 0) fail('ProcessExit');
  check();
  replyCheck(!!completed);
  await send(completed);
}

function faultName(code,reason) {
  replyCheck(integer(code,7) && (code === 7 ? integer(reason,4) : reason === undefined));
  return code === 7 ? reasons[reason] : faultNames[code];
}

export function encodePoint(v) {
  if (!v.bytes) return v;
  const point = {type:v.type,tag:v.tag,text:text(v.bytes,'MalformedReply')};
  if (v.counts) point.counts = v.counts.map(n => n === null ? null : String(n));
  return point;
}

/* Child stdout is data, including when a provider prints unexpectedly.
   Recreate only closed records. Never forward a child's diagnostics. */
export function processPoint(d,frame) {
  const {type,tag} = frame;
  if (type === 'E') {
    replyCheck(integer(tag,2));
    if (tag === 2) {
      replyCheck(integer(frame.kind,3) && integer(frame.phase,4));
      return {type,tag,kind:frame.kind,phase:frame.phase};
    }
    return {type,tag,bytes:checkedBytes(frame.text,d.bytes)};
  }
  replyCheck(type === 'R' && integer(tag,1));
  if (tag === 1) return providerFault(faultName(frame.fault,frame.reason));
  replyCheck(Array.isArray(frame.counts) && frame.counts.length === 5);
  let counts;
  try { counts = frame.counts.map(usageCount); } catch { fail('MalformedReply'); }
  return {type,tag,bytes:checkedBytes(frame.text,d.reply),counts};
}

async function codexTurn(io, site) {
  const {d} = io;
  const env = site.paths ? {PARLEY_CODEX:ticket(site,false,io.until),
                            CODEX_API_KEY:apiKey('CODEX_API_KEY')} : {};
  const client = new site.sdk.Codex({
    codexPathOverride:site.path,env,config:codexOptions(d.turn)
  });
  const thread = client.startThread({
    workingDirectory:site.root, sandboxMode:d.mode ? 'workspace-write' : 'read-only',
    model:d.model,approvalPolicy:'never',webSearchMode:'disabled',
    skipGitRepoCheck:true,networkAccessEnabled:false
  });
  if (thread.id !== null) fail('LostSession');
  io.start();
  let iterator, relayPid = 0, childPid = 0;
  const untrack = () => {
    if (childPid > 0) { trackChild(childPid,false,false); childPid = 0; }
    if (relayPid > 0) { trackChild(relayPid,false,false); relayPid = 0; }
  };
  const forceStop = () => {
    if (childPid > 0) { try { process.kill(childPid,'SIGKILL'); } catch {} }
    if (relayPid > 0) { try { process.kill(relayPid,'SIGKILL'); } catch {} }
    untrack();
  };
  const pendingStream = thread.runStreamed(io.prompt,{signal:io.signal});
  io.onClose(async () => {
    try {
      if (!iterator) {
        const opened = await pendingStream.catch(() => null);
        if (typeof opened?.events?.[Symbol.asyncIterator] === 'function')
          iterator = opened.events[Symbol.asyncIterator]();
      }
      if (iterator) await iterator.return?.();
    } finally { untrack(); }
  }, forceStop);
  const {events} = await pendingStream;
  replyCheck(typeof events?.[Symbol.asyncIterator] === 'function');
  if (!iterator) iterator = events[Symbol.asyncIterator]();
  let session = false, started = false, final, total, frames = 0;
  // Implicit AsyncIteratorClose can hang before publishing an earlier
  // overflow or protocol fault. Bound return() with the cleanup timer.
  for (;;) {
    io.alive();
    const {value:event,done} = await iterator.next();
    if (done) break;
    io.alive();
    bounded(++frames <= MAX_FRAMES);
    if (total) continue;
    replyCheck(typeof event?.type === 'string');
    if (event.type === 'thread.started') {
      if (session || typeof event.thread_id !== 'string' || !event.thread_id) fail('LostSession');
      if (site.paths) {
        if (integer(event.parleyPid) && event.parleyPid > 0) {
          relayPid = event.parleyPid;
          trackChild(relayPid,false,true);
        }
        if (integer(event.parleyChildPid) && event.parleyChildPid > 0) {
          childPid = event.parleyChildPid;
          trackChild(childPid,false,true);
        }
      }
      session = true;
      continue;
    }
    if (event.type === 'turn.failed' && event.error?.parleyFault !== undefined)
      fail(faultName(event.error.parleyFault,event.error.parleyReason));
    if (event.type === 'error' || event.type === 'turn.failed')
      fail(classify(event.error ?? event));
    if (!session) fail('LostSession');
    if (event.type === 'turn.started') {
      permitted(!started);
      started = true;
      continue;
    }
    replyCheck(started);
    if (event.type === 'turn.completed') {
      replyCheck(final !== undefined);
      total = countsOf(event.usage,codexKeys);
      /* SDK 0.177.4 inserts zero on absence. The bounded CLI bridge
         carries the original presence bit in the enclosing event. */
      if (event.parleyCacheWriteAbsent === true) total[3] = null;
      continue;
    }
    const status = ['item.started','item.updated','item.completed'].indexOf(event.type);
    const item = event.item;
    replyCheck(status >= 0 && typeof item?.type === 'string');
    switch (item.type) {
    case 'agent_message': {
      const bytes = checkedBytes(item.text,d.bytes);
      io.notice({type:'E',tag:1,bytes});
      if (status === 2) final = bytes;
      break;
    }
    case 'command_execution': case 'file_change': case 'web_search': case 'mcp_tool_call':
      tool(io,toolKind(item.type),phase(item.status,status));
      break;
    case 'reasoning': case 'todo_list': case 'error': break;
    default: fail('MalformedReply');
    }
  }
  replyCheck(!!total);
  io.reply(final,total);
}

const piKeys = ['input','output','cacheRead','cacheWrite','reasoning'];

/* Pi's OpenAI bridge subtracts cached tokens from input and supplies
   zeros for absent fields. Preserve the original counts at the point
   where we can still distinguish these cases. */
function piData(io,event) {
  replyCheck(typeof event.type === 'string' && !io.wireCounts);
  const {response} = event;
  switch (event.type) {
  case 'response.completed': {
    replyCheck(object(response));
    const usage = response.usage;
    const [input,output] = countsOf(usage,['input_tokens','output_tokens']);
    const [read,written] = countsOf(usage?.input_tokens_details,['cached_tokens','cache_write_tokens']);
    const [reasoning] = countsOf(usage?.output_tokens_details,['reasoning_tokens']);
    io.wireCounts = [input,output,read,written,reasoning];
    break;
  }
  case 'response.refusal.delta': case 'response.refusal.done': fail('Refused'); break;
  case 'response.failed': case 'error': fail(classify(response?.error ?? event.error ?? event)); break;
  case 'response.incomplete':
    if (response?.incomplete_details?.reason === 'max_output_tokens') fail('Over');
    if (response?.incomplete_details?.reason === 'content_filter') fail('Refused');
    fail('MalformedReply');
  }
}

async function* piLines(io,body) {
  for await (const line of lines(body)) {
    io.alive();
    const s = text(line,'MalformedReply').replace(/\r$/,'');
    // SSE also ends a line at a bare CR. Refuse it so that every line
    // forwarded to the SDK parser is the line checked here.
    replyCheck(!s.includes('\r'));
    if (s.startsWith('data:')) {
      const data = s.slice(5).trimStart();
      if (data === '[DONE]') replyCheck(!!io.wireCounts);
      else piData(io,frameObject(encode.encode(data)));
    } else replyCheck(!s || s.startsWith(':') || s.startsWith('event:'));
    const out = room(line.length+1);
    out.set(line);
    out[line.length] = 10;
    yield out;
  }
  replyCheck(!!io.wireCounts);
}

export function piFetch(io,request,owner = null) {
  let used = false;
  function reject(err) {
    const code = classify(err);
    io.reject(code);
    return new Refusal(code);
  }
  return async (url,options) => {
    try {
      io.alive();
      const endpoint = 'https://api.openai.com/v1/responses';
      permitted(!used && String(url) === endpoint && options?.method === 'POST');
      used = true;
      const body = frameObject(checkedBytes(options.body,FRAME_BYTES));
      permitted(body.model === io.d.model && body.stream === true &&
                !body.previous_response_id && (body.tools === undefined ||
                  (Array.isArray(body.tools) && !body.tools.length)));
      if (io.d.fuel > 1) {
        // Recheck the actual outgoing request after SDK conversion.
        // Only local message history can supply earlier turns.
        permitted(owner?.current === io && body.store === false &&
                  body.conversation === undefined && body.previous_response_id === undefined &&
                  body.instructions === undefined && body.prompt === undefined && !body.background);
        const head = body.input?.[0];
        if (!['developer','system'].includes(head?.role) || typeof head.content !== 'string' ||
            head.content !== owner.session.systemPrompt) fail('LostSession');
        verifyTurns(body.input,[...owner.history,io.prompt],1,true);
      }
      const signal = options.signal ? AbortSignal.any([options.signal,io.signal]) : io.signal;
      let response;
      try { response = await request(endpoint,{...options,redirect:'error',signal}); }
      catch (e) {
        const code = classify(e);
        fail(code === 'UnknownReason' ? 'Transport' : code);
      }
      if (!response.ok) {
        void drain(() => response.body?.cancel());
        fail(classify(response));
      }
      if (!response.body || !response.headers.get('content-type')?.startsWith('text/event-stream')) {
        void drain(() => response.body?.cancel());
        fail('MalformedReply');
      }
      const data = piLines(io,response.body);
      return new Response(new ReadableStream({
        async pull(controller) {
          try {
            const {value,done} = await data.next();
            if (done) controller.close();
            else controller.enqueue(value);
          } catch (e) { controller.error(reject(e)); }
        },
        cancel() { return drain(() => data.return()); }
      }),{status:response.status,headers:response.headers});
    } catch (e) { throw reject(e); }
  };
}

function piOptions(d, site) {
  const {sdk,root:cwd,home:agentDir} = site;
  const settingsManager = sdk.SettingsManager.inMemory({
    retry:{enabled:false,maxRetries:0,provider:{maxRetries:0,timeoutMs:d.turn}},
    compaction:{enabled:false},cacheWarming:'off'
  });
  const resourceLoader = new sdk.DefaultResourceLoader({
    cwd,agentDir,settingsManager,noExtensions:true,noSkills:true,noContextFiles:true,
    noPromptTemplates:true,noThemes:true,systemPrompt:'Answer the given prompt. No tools.'
  });
  return {cwd,agentDir,settingsManager,resourceLoader,sessionManager:sdk.SessionManager.inMemory(cwd),
          tools:[],noTools:'all',thinkingLevel:'off'};
}

/* A fixed built-in model on an isolated runtime. Limit the model call
   itself, independently of the session's automatic retry settings. */
export async function openPiSession(io, site, owner = null) {
  const {d} = io, opts = piOptions(d,site);
  const {resourceLoader:loader,settingsManager:settings} = opts;
  // The default store creates auth.json even on an availability check.
  // Only the provider-specific environment in the isolated child can
  // supply an API key. There is no file, login or refresh workflow.
  const credentials = {
    async read() {}, async list() { return []; },
    async modify() { fail('Denied'); }, async delete() { fail('Denied'); }
  };
  const runtime = await site.sdk.ModelRuntime.create({
    credentials,modelsPath:null,allowModelNetwork:false,signal:io.signal
  });
  if (typeof runtime.dispose === 'function') (owner ?? io).onClose(() => runtime.dispose());
  io.alive();
  const model = runtime.getAvailableSnapshot().find(m => m.provider === 'openai' && m.id === d.model);
  if (!model || !runtime.hasConfiguredAuth(model.provider)) fail('Unavailable');
  permitted(model.api === 'openai-responses');
  await loader.reload();
  io.alive();
  const extensions = loader.getExtensions();
  permitted(!extensions.extensions.length && !extensions.errors.length &&
            !loader.getAgentsFiles().agentsFiles.length &&
            settings.getProviderRetrySettings().maxRetries === 0 &&
            settings.getCacheWarmingMode() === 'off');
  const modelRuntime = new Proxy(runtime,{
    get(target,key) {
      if (key === 'streamSimple') return (selected,context,options) => {
        const turn = owner ? piContext.getStore() : io;
        if (owner) permitted(!!turn && owner.current === turn);
        turn.alive();
        if (!turn.started?.() || turn.requested || selected?.id !== d.model ||
            selected.provider !== model.provider ||
            selected.api !== 'openai-responses' || selected.baseUrl !== model.baseUrl ||
            options?.maxRetries !== 0 || context?.tools?.length) {
          turn.reject?.('Denied');
          fail('Denied');
        }
        if (owner) {
          try {
            const messages = context?.messages;
            const expected = [...owner.history,turn.prompt];
            const offset = verifyControl(owner,owner.session.messages,true);
            verifyTurns(owner.session.messages,expected,offset);
            if (verifyControl(owner,messages,false) !== offset) fail('LostSession');
            verifyTurns(messages,expected,offset);
          } catch (e) {
            turn.reject(classify(e));
            throw e;
          }
        }
        turn.requested = true;
        return target.streamSimple(selected,context,site.request ?
          {...options,fetch:piFetch(turn,site.request,owner)} : options);
      };
      const value = Reflect.get(target,key,target);
      return typeof value === 'function' ? value.bind(target) : value;
    }
  });
  const {session} = await site.sdk.createAgentSession({...opts,modelRuntime,model});
  permitted(object(session) && !piSessions.has(session));
  piSessions.add(session);
  (owner ?? io).onClose(() => session.dispose());
  io.alive();
  permitted(session.model?.id === model.id && session.model.provider === model.provider &&
            !session.getActiveToolNames().length && !session.messages.length &&
            session.autoRetryEnabled === false && session.autoCompactionEnabled === false);
  return session;
}

function verifyHistory(owner) {
  const {session,d,history} = owner;
  permitted(session.isIdle === true && session.model?.id === d.model && session.model.provider === 'openai' &&
            !session.getActiveToolNames().length && session.autoRetryEnabled === false &&
            session.autoCompactionEnabled === false);
  verifyTurns(session.messages,history,verifyControl(owner,session.messages,false));
}

/* Pi copies its system record into the model context. Pin its contents
   from the private session exactly once, before the first dispatch. */
function verifyControl(owner,messages,initial) {
  if (!Array.isArray(messages)) fail('LostSession');
  const offset = Number(messages[0]?.role === 'system');
  if (offset) {
    const {session} = owner, head = messages[0];
    permitted(head.content === '' && object(head.sections) &&
              !head.toolsAdded?.length && !head.toolsRemoved?.length &&
              session.systemPrompt?.includes('Answer the given prompt. No tools.'));
    const digest = createHash('sha384').update(checkedBytes(
      JSON.stringify([head.sections,session.systemPrompt]),MAX_TEXT)).digest('hex');
    if (initial && owner.count === 1 && owner.control === undefined) owner.control = digest;
    if (digest !== owner.control) fail('LostSession');
  } else if (owner.control !== undefined) fail('LostSession');
  return offset;
}

function verifyTurns(messages,history,offset,wire = false) {
  if (!Array.isArray(messages) || messages.length !== history.length + offset) fail('LostSession');
  for (let i = 0; i < history.length; ++i) {
    const m = messages[i+offset];
    if (m?.role !== (i % 2 ? 'assistant' : 'user')) fail('LostSession');
    if (wire && ((m.type !== undefined && m.type !== 'message') ||
                 (i % 2 && m.status !== 'completed'))) fail('LostSession');
    const kind = wire ? (i % 2 ? 'output_text' : 'input_text') : 'text';
    const parts = !wire && typeof m.content === 'string' ? [{type:'text',text:m.content}] : m.content;
    if (!Array.isArray(parts) || parts.length > MAX_FRAMES) fail('LostSession');
    let at = 0;
    for (const part of parts) {
      if (part?.type !== kind || typeof part.text !== 'string' ||
          !history[i].startsWith(part.text,at)) fail('LostSession');
      at += part.text.length;
    }
    if (at !== history[i].length) fail('LostSession');
  }
}

async function piTurn(io, site, owner = null) {
  if (owner && owner.count > 1 && !owner.session) fail('LostSession');
  const session = owner?.session ?? await openPiSession(io,site,owner);
  io.alive();
  if (owner) {
    owner.session = session;
    verifyHistory(owner);
  }
  const reader = new DeltaReader(io);
  let final, total, ended = false;
  const off = session.subscribe(event => {
    if (owner && piContext.getStore() !== io) return;
    io.callback(() => onEvent(event));
  });
  function onEvent(event) {
    if (ended) return;
    replyCheck(typeof event?.type === 'string');
    switch (event.type) {
    case 'message_update': {
      const part = event.assistantMessageEvent;
      replyCheck(typeof part?.type === 'string');
      if (part.type === 'text_delta') reader.push(part.delta);
      if (part.type === 'text_end') reader.flush();
      break;
    }
    case 'tool_execution_start': case 'tool_execution_update': case 'tool_execution_end':
      reader.flush();
      tool(io,toolKind(event.toolName),event.type === 'tool_execution_start' ? 0 :
        event.type === 'tool_execution_update' ? 1 : event.isError ? 3 : 2);
      break;
    case 'message_end': {
      const m = event.message;
      if (m?.role !== 'assistant') return;
      reader.flush();
      if (m.stopReason === 'aborted') fail('Cancelled');
      if (m.stopReason === 'length') fail('Over');
      if (m.stopReason === 'refusal') fail('Refused');
      if (m.stopReason === 'error') fail(classify(m.error ?? m));
      replyCheck(m.stopReason === 'stop' || m.stopReason === 'toolUse');
      const usage = countsOf(m.usage,piKeys);
      total = total ? total.map((n,i) => {
        if (n === null || usage[i] === null) return null;
        const sum = n + usage[i];
        replyCheck(sum <= 18446744073709551615n);
        return sum;
      }) : usage;
      final = m;
      break;
    }
    case 'auto_retry_start': case 'auto_compaction_start':
    case 'summarization_retry_attempt_start': fail('Denied'); break;
    case 'agent_end': ended = true; break;
    default: break;
    }
  }
  let detached = false;
  function detach() {
    if (detached) return;
    detached = true;
    return off();
  }
  io.onClose(detach);
  io.onCancel(() => session.abort());
  io.start();
  await session.prompt(io.prompt,{expandPromptTemplates:false});
  io.alive();
  reader.flush();
  replyCheck(ended && final?.stopReason === 'stop' && Array.isArray(final.content));
  const out = room(io.d.reply);
  let n = 0, found = false;
  bounded(final.content.length <= MAX_FRAMES);
  for (const part of final.content) {
    replyCheck(typeof part?.type === 'string');
    if (part.type !== 'text') continue;
    const bytes = checkedBytes(part.text,out.length-n);
    out.set(bytes,n);
    n += bytes.length;
    found = true;
  }
  replyCheck(found);
  if (site.request) replyCheck(!!io.wireCounts);
  if (owner) {
    permitted(io.requested === true);
    try { await detach(); } catch { fail('LostSession'); }
    io.alive();
    owner.history.push(io.prompt,text(out.subarray(0,n)));
    verifyHistory(owner);
  }
  io.reply(out.subarray(0,n),io.wireCounts ?? total);
}

/* Production has one resolver. No flags, environment values or workflow
   bytes can assert an ACP policy, install a connector or select a binary. */
const PREFLIGHT_CODES = ['Denied','UnaccountedWork','UnsupportedHost','UnsupportedDeadline','Expired',
                         'NoCapacity'];
const PROBE_MS = 15000;

function checkLiveHost() {
  permitted(process.platform === 'darwin' && process.arch === 'arm64');
  // Node can propagate coverage even when spawn has an explicit env.
  try {
    permitted(!process.env.NODE_PATH && !process.env.NODE_OPTIONS && !process.env.NODE_V8_COVERAGE);
  } catch { fail('Denied'); }
}

function trackChild(pid,group,active) {
  if (!isMainThread && parentPort && pid > 0) {
    try { parentPort.postMessage({child:true,pid,group:!!group,active}); } catch {}
  }
}

function apiKey(name) {
  let key;
  try { key = process.env[name]; } catch { fail('Denied'); }
  if (!key || key.length > 4096 || /[^!-~]/.test(key)) fail('Unavailable');
  return key;
}

function cleanEnv(paths) {
  return {HOME:paths.home.path,PATH:'/usr/bin:/bin',LANG:'en_US.UTF-8'};
}

async function nativeCli(paths,isCancelled = null) {
  const path = paths.sdk.path+'/bin/codex';
  try {
    const info = await fingerprintAsync(path,{size:CODEX_NATIVE.size,executable:true},isCancelled);
    if (info.digest !== CODEX_NATIVE.digest) fail('Unavailable');
    return path;
  } catch (e) {
    const code = classify(e);
    if (code === 'Denied' || code === 'Cancelled') fail(code);
    fail('Unavailable');
  }
}

function writeAsync(fd,bytes) {
  return new Promise((resolve,reject) => {
    let n = 0;
    function step() {
      if (n >= bytes.length) return resolve();
      fsWrite(fd,bytes,n,bytes.length-n,null,(err,count) => {
        if (err || !count) return reject(new Refusal('OutputFailure'));
        n += count;
        step();
      });
    }
    step();
  });
}

function frameWriteAsync(point) {
  return writeAsync(1,encode.encode(JSON.stringify(point)+'\n'));
}

async function inputBytes(stream,max) {
  const data = room(max);
  let used = 0;
  for await (const part of stream) {
    replyCheck(part instanceof Uint8Array);
    bounded(part.length <= max-used);
    data.set(part,used);
    used += part.length;
  }
  return data.subarray(0,used);
}

/* Use a positive pid owned by this turn only. The profile disallows
   execution of helpers, shells and other binaries. Never inherit stderr
   or startup options. There is a watchdog even during preflight. */
function childProcess(paths,d,program,args,env,until,offline = false,sandboxMode = d.mode) {
  recheck(paths,d.mode);
  return monitored(sandbox,sandboxArgs(program,paths.root.path,sandboxMode,args,offline),
                   paths.root.path,env,until);
}

/* A group child leads a new process group, so stopping it also stops
   the sandboxed processes it started. Deno may refuse a group signal
   without full run permission. Then send catchable SIGTERM first so a
   relay can kill its child before escalating to SIGKILL. */
function monitored(program,args,cwd,env,until,group = false) {
  remainingTime(until,MAX_TIME);
  const child = spawn(program,args,{cwd,stdio:['pipe','pipe','ignore'],shell:false,env,
                                    detached:group});
  let closed = false, groupDone = !group, cause, stdinCause, ignoreStdoutAbort = false, killTimer;
  trackChild(child.pid,group,true);
  const killGroup = () => {
    if (groupDone || !(child.pid > 0)) return true;
    try {
      process.kill(-child.pid,'SIGKILL');
      groupDone = true;
      return true;
    } catch (e) {
      if (e?.code === 'ESRCH') { groupDone = true; return true; }
      return false;
    }
  };
  const forceKill = () => {
    clearTimeout(killTimer);
    if (group && killGroup()) {
      trackChild(child.pid,group,false);
      return;
    }
    if (!closed) { try { child.kill('SIGKILL'); } catch {} }
    trackChild(child.pid,group,false);
  };
  const stop = () => {
    clearTimeout(killTimer);
    if (group && killGroup()) {
      trackChild(child.pid,group,false);
      return;
    }
    if (!closed) {
      if (group) {
        try { child.kill('SIGTERM'); } catch {}
        killTimer = setTimeout(() => {
          if (!closed) { try { child.kill('SIGKILL'); } catch {} }
        }, 50);
        killTimer.unref?.();
      } else {
        try { child.kill('SIGKILL'); } catch {}
      }
    }
    if (closed || !group) trackChild(child.pid,group,false);
  };
  const timeout = setTimeout(() => { cause ??= 'TimedOut'; stop(); },
    Math.min(MAX_TIME,Math.max(0,Math.floor(until-instant()))));
  const exit = new Promise(resolve => {
    child.once('error',e => { cause ??= classify(e); });
    child.stdin.on('error',e => {
      if (e?.code === 'EPIPE') stdinCause ??= 'Transport';
      else cause ??= 'Transport';
    });
    child.stdout.on('error',e => {
      if (ignoreStdoutAbort && (e?.code === 'ABORT_ERR' || e?.name === 'AbortError')) return;
      cause ??= 'Transport';
    });
    child.once('close',(code,signal) => {
      closed = true;
      clearTimeout(timeout);
      clearTimeout(killTimer);
      if (group) killGroup();
      trackChild(child.pid,group,false);
      resolve(signal ? null : code);
    });
  });
  return {
    child,stop,forceKill,exit,
    detachStdout() { ignoreStdoutAbort = true; },
    check(strictStdin = true) {
      if (cause) fail(cause);
      if (strictStdin && stdinCause) fail(stdinCause);
    },
    fatalCheck() { if (cause) fail(cause); }
  };
}

async function codexProbe(paths,d,cutoff,onHandle = null,isCancelled = null) {
  const program = await nativeCli(paths,isCancelled);
  const env = {...cleanEnv(paths),CODEX_HOME:paths.home.path};
  const until = Math.min(cutoff,instant()+PROBE_MS);
  async function probe(args,size) {
    if (isCancelled?.()) fail('Cancelled');
    // Probes never write. Check the turn's roots, then run read-only.
    const p = childProcess(paths,d,program,args,env,until,true,0);
    onHandle?.(p);
    try {
      p.child.stdin.end();
      const value = text(await inputBytes(p.child.stdout,size),'Unavailable');
      const status = await p.exit;
      p.check();
      permitted(status === 0);
      return value;
    } finally { p.forceKill(); onHandle?.(undefined); }
  }
  if ((await probe(['--version'],128)).trim() !== CODEX_NATIVE.version) fail('Unavailable');
  verifyFeatures(await probe(featureArgs(d,paths.root.path),MAX_TEXT),
                 d.mode ? writeProfile : readProfile);
}

/* timeOrigin follows the wall clock when each process or worker starts.
   Pass a relative budget across that boundary, never an absolute time,
   so a clock step between the two starts cannot move a deadline. */
function ticket(site,probe,until) {
  const {paths,offset,cap} = site;
  const remaining = remainingTime(until,MAX_TIME);
  return JSON.stringify({paths,offset,cap,probe,remaining,hash:moduleSHA384,parent:process.pid});
}

/* Exercise the exact shebang and executable before the workflow grant.
   In particular a Deno parent must establish the Node relay pin too. */
async function probeRelay(site,d) {
  const until = Math.min(site.cutoff,instant()+PROBE_MS);
  recheck(site.paths,d.mode);
  const p = monitored(site.paths.self.path,codexArgs(d,site.root),site.home,
                      {PARLEY_CODEX:ticket(site,true,until)},until,true);
  try {
    p.child.stdin.end();
    const body = await inputBytes(p.child.stdout,2048);
    const status = await p.exit;
    p.check();
    permitted(status === 0);
    const value = frameObject(body);
    if (typeof value.preflight === 'string' && PREFLIGHT_CODES.includes(value.preflight))
      fail(value.preflight);
    if (value.type === 'turn.failed')
      fail(faultName(value.error?.parleyFault,value.error?.parleyReason));
    if (value.engine !== NODE_VERSION) fail('UnsupportedHost');
    permitted(value.ready === moduleSHA384);
  } finally { p.stop(); }
}

async function liveSite(live,d,offset) {
  const {paths,cap} = live;
  permitted(modelId(d.model));
  const site = {paths,cap,offset,cutoff:live.cutoff,root:paths.root.path,home:paths.home.path,
                sandbox:d.mode,retries:0,extraPrompts:0};
  try {
    if (d.provider === 2) {
      permitted(!d.mode);
      isolatedPi.set(site,d);
      checkSite(d,site);
      await piProcess(site,null);
    } else {
      recheck(paths,d.mode);
      Object.assign(site,await installedProvider(d.provider,paths.sdk.path));
      if (d.provider === 0) {
        // agy 1.5.14 cannot attest the retry and extension controls.
        // No permission callback can establish these before prompting.
        checkSite(d,site);
      } else {
        accessSync(paths.self.path,constants.X_OK);
        if (isDeno) {
          const command = paths.self.path;
          permitted(Deno.permissions.querySync({name:'run',command}).state === 'granted');
        }
        checkSite(d,site);
        await probeRelay(site,d);
        apiKey('CODEX_API_KEY');
        site.path = paths.self.path;
      }
    }
    return Object.freeze(site);
  } catch (e) {
    const code = classify(e);
    if (code === 'TimedOut') fail('UnsupportedDeadline');
    if (PREFLIGHT_CODES.includes(code)) fail(code);
    fail('Unavailable');
  }
}

function imageDescriptors(image) {
  const m = image.manifest;
  const noop = () => -1;
  let instance, mem;
  try {
    instance = new WebAssembly.Instance(image.module,{parley:{start:noop,wait:noop,read:noop,cancel:noop}});
    mem = new DataView(instance.exports.memory.buffer);
  } catch { fail('NoCapacity'); }
  valid(mem.byteLength === m.pages * 65536 && !word(mem,0) && !word(mem,4));
  return checkDescriptors(mem,m);
}

/* The SDK starts this same file as its executable. A child has no
   general command mode. Re-open the image and recover the descriptor
   by offset, constrain the cap and compare every generated argument. */
function childSite(image,encoded,provider) {
  checkLiveHost();
  permitted(typeof encoded === 'string' && encoded.length <= 16384);
  const t = JSON.parse(encoded);
  permitted(t.parent === process.ppid && t.hash === moduleSHA384 && integer(t.cap,64) &&
            t.cap >= image.manifest.p && t.cap > 0 && typeof t.probe === 'boolean' &&
            t.paths?.self?.path === fileURLToPath(import.meta.url));
  preflight(image.manifest,[],environment());
  const d = imageDescriptors(image).get(t.offset);
  permitted(d && d.provider === provider && modelId(d.model));
  permitted(integer(t.remaining,t.probe ? PROBE_MS : sessionWindow(d)));
  const until = instant()+t.remaining;
  remainingTime(until,d.turn);
  recheck(t.paths,d.mode);
  return {...t,d,until};
}

async function codexChild(image,argv) {
  let processHandle, watch, limitTimer, cancelled = false, isProbe = false;
  const stop = (exitNow = false) => {
    cancelled = true;
    processHandle?.forceKill?.();
    if (exitNow) {
      clearInterval(watch);
      clearTimeout(limitTimer);
      try { process.stdin.destroy(); } catch {}
      process.exit(1);
    }
  };
  const onTerm = () => stop(true);
  /* Never open the stdout stream object here. Writes use async fd 1 I/O
     so fd 1 stays blocking and SIGTERM/watch remain responsive if stdout stalls. */
  process.once('SIGTERM',onTerm);
  try {
    try { isProbe = JSON.parse(process.env.PARLEY_CODEX).probe === true; } catch {}
    const {paths,d,probe,until,parent} = childSite(image,process.env.PARLEY_CODEX,1);
    isProbe = probe;
    const isCancelled = () => cancelled || process.ppid !== parent;
    // Nothing kills this relay's child when the launcher dies abruptly.
    watch = setInterval(() => { if (process.ppid !== parent) stop(true); },25);
    watch.unref?.();
    limitTimer = setTimeout(() => stop(true),Math.max(0,Math.floor(until-instant())));
    limitTimer.unref?.();
    const args = codexArgs(d,paths.root.path);
    permitted(argv.length === args.length && args.every((s,i) => s === argv[i]));
    if (probe) {
      permitted(!process.env.CODEX_API_KEY);
      await inputBytes(process.stdin,0);
      await codexProbe(paths,d,until,h => { processHandle = h; },isCancelled);
      await frameWriteAsync({ready:moduleSHA384,engine:process.version});
      return 0;
    }
    const data = await inputBytes(process.stdin,MAX_TEXT);
    text(data,'MalformedReply');
    const env = {...cleanEnv(paths),CODEX_HOME:paths.home.path,CODEX_API_KEY:apiKey('CODEX_API_KEY')};
    const program = await nativeCli(paths,isCancelled);
    const flags = ['--ignore-user-config','--ignore-rules','--ephemeral','--strict-config'];
    if (isCancelled()) fail('Cancelled');
    processHandle = childProcess(paths,d,program,[...args,...flags,'-'],env,until);
    const p = processHandle;
    p.child.stdin.end(data);
    await codexFrames(p.child.stdout,p.exit,frame => frameWriteAsync(
      frame.type === 'thread.started'
        ? {...frame,parleyPid:process.pid,parleyChildPid:p.child.pid} : frame
    ),() => p.check(true),() => p.fatalCheck());
  } catch (e) {
    // A recorded watchdog, spawn or stdout fault explains a truncated stream.
    let code = classify(e);
    try { processHandle?.fatalCheck(); } catch (c) { code = classify(c); }
    if (isProbe && ['UnsupportedHost','UnsupportedDeadline','UnaccountedWork','Expired'].includes(code)) {
      await frameWriteAsync({preflight:code}).catch(() => {});
    } else {
      const f = providerFault(code);
      await frameWriteAsync({type:'turn.failed',error:{parleyFault:f.fault,parleyReason:f.reason}}).catch(() => {});
    }
  } finally {
    clearInterval(watch);
    clearTimeout(limitTimer);
    stop(false);
    process.off('SIGTERM',onTerm);
  }
  return 0;
}

function sessionWindow(d) {
  return d.fuel > 1 ? d.fuel * (d.turn+d.grace+d.count+2) : d.turn;
}

/* One sandboxed process for a single ask or for an entire serial site.
   A separate probe constructs and disposes a session without a prompt. */
function launchPi(site,io,until) {
  const d = isolatedPi.get(site), {paths} = site;
  const runtime = realpathSync(isDeno ? '/opt/homebrew/bin/deno' : '/opt/homebrew/bin/node');
  const env = {...cleanEnv(paths),PI_OFFLINE:'1',DENO_NO_UPDATE_CHECK:'1',
               PARLEY_PI:ticket(site,!io,until)};
  try { env.OPENAI_API_KEY = apiKey('OPENAI_API_KEY'); }
  catch (e) { if (io || classify(e) !== 'Unavailable') throw e; }
  // The child already runs under cleanEnv(paths) and Seatbelt readProfile.
  // Scope Deno filesystem reads to the checked paths; keep --allow-env and
  // --allow-sys because Pi SDK reads unset provider env names and OS info.
  const allowRead = [paths.self.path,site.root,paths.sdk.path].join(',');
  const flags = isDeno ? ['run','--no-config','--no-lock','--no-prompt','--no-remote',
    '--cached-only','--node-modules-dir=manual','--allow-read='+allowRead,
    '--allow-env','--allow-sys',
    ...(io ? ['--allow-net=api.openai.com:443'] : [])] : ['--experimental-wasm-jspi'];
  const args = [...flags,paths.self.path,'--live',String(site.cap),site.root,paths.sdk.path,'--pi-child'];
  // A granted turn delivers its terminal first and may then close the
  // session within the cleanup grace. The exit status confirms cleanup.
  const watchdog = io && d.fuel === 1 ? Math.min(site.cutoff,until+d.grace) : until;
  return childProcess(paths,d,runtime,args,env,watchdog,!io);
}

async function piProcess(site,io) {
  const d = isolatedPi.get(site);
  const until = io ? io.until : Math.min(instant()+PROBE_MS,site.cutoff);
  const p = launchPi(site,io,until);
  const frames = readFrames(p.child.stdout);
  let terminal;
  try {
    if (io) {
      const hardStop = () => { p.detachStdout(); p.forceKill(); };
      io.onClose(async () => {
        // Drain stdout cleanly to EOF instead of calling frames.return()
        // early (which emits ABORT_ERR on an open pipe in Node and Deno).
        const tail = await frames.next();
        replyCheck(tail.done);
        const status = await p.exit;
        p.check(terminal?.tag === 0);
        permitted(status === 0);
      },hardStop);
      // A cancelled or failed turn stops at once. Only success waits.
      io.onCancel(hardStop);
      io.start();
    }
    p.child.stdin.end(io ? encode.encode(io.prompt) : undefined);
    for (;;) {
      const {value:frame,done} = await frames.next();
      if (done) break;
      if (!io && frame.type === 'P' && typeof frame.preflight === 'string' &&
          PREFLIGHT_CODES.includes(frame.preflight)) fail(frame.preflight);
      replyCheck(!terminal);
      const point = processPoint(d,frame);
      if (point.type === 'E') {
        replyCheck(!!io);
        io.notice(point);
      } else {
        terminal = point;
        if (io) break;
      }
    }
    if (io && terminal) {
      if (terminal.tag === 1) p.fatalCheck();
      else p.check(true);
    } else {
      const status = await p.exit;
      if (terminal?.tag === 1) p.fatalCheck();
      else p.check(true);
      if (status !== 0 && terminal?.tag !== 1) fail(io ? 'ProcessExit' : 'Denied');
    }
    replyCheck(terminal);
    if (terminal.tag === 1) fail(faultName(terminal.fault,terminal.reason));
    if (io) io.reply(terminal.bytes,terminal.counts);
  } catch (e) {
    p.detachStdout();
    p.forceKill();
    throw e;
  } finally { if (!io) { p.detachStdout(); p.forceKill(); } }
}

/* One request in flight. Require a fresh acknowledgement before sending
   any prompt. A late terminal cannot grant or satisfy a new request. */
export function piLink(d,p) {
  const frames = readFrames(p.child.stdout);
  let generation = 0, busy = false, closed = false, stopped = false;
  function stop() {
    if (stopped) return;
    stopped = true;
    p.detachStdout();
    p.forceKill();
  }
  async function send(message) {
    if (closed || stopped || p.child.stdin.destroyed) fail('LostSession');
    const buf = JSON.stringify(message)+'\n';
    await new Promise((resolve,reject) => {
      p.child.stdin.write(buf,e => e ? reject(new Refusal('LostSession')) : resolve());
    });
  }
  async function take() {
    const {value,done} = await frames.next();
    if (done) fail('LostSession');
    replyCheck(value.generation === generation);
    return value;
  }
  async function turn(io) {
    if (closed || stopped || busy || generation >= d.fuel) fail('LostSession');
    busy = true;
    ++generation;
    io.onCancel(stop);
    try {
      await send({type:'begin',generation,remaining:remainingTime(io.until,d.turn)});
      const greeting = await take();
      if (greeting.type === 'R' && greeting.tag === 1)
        fail(faultName(greeting.fault,greeting.reason));
      replyCheck(greeting.type === 'ready');
      io.alive();
      p.check();
      const remaining = remainingTime(io.until,d.turn);
      io.start();
      await send({type:'prompt',generation,prompt:io.prompt,remaining});
      for (;;) {
        const point = processPoint(d,await take());
        if (point.type === 'E') io.notice(point);
        else {
          if (point.tag === 1) fail(faultName(point.fault,point.reason));
          p.check();
          io.reply(point.bytes,point.counts);
          return;
        }
      }
    } catch (e) {
      stop();
      throw e;
    } finally { busy = false; }
  }
  async function close() {
    if (closed) return;
    closed = true;
    p.child.stdin.end();
    if (!stopped) replyCheck((await frames.next()).done);
    const status = await p.exit;
    if (!stopped) {
      p.check();
      permitted(status === 0);
    }
  }
  return {turn,close,stop};
}

function piSerialProcess(site,io,owner) {
  if (!owner.link) {
    if (owner.count !== 1) fail('LostSession');
    const until = Math.min(site.cutoff,instant()+sessionWindow(io.d));
    const p = launchPi(site,io,until);
    owner.link = piLink(io.d,p);
    owner.onClose(owner.link.close,owner.link.stop);
  }
  return owner.link.turn(io);
}

export async function piDialogChild(d,site,stream,send) {
  checkSite(d,site);
  permitted(d.provider === 2 && !d.mode && d.fuel > 1);
  const frames = readFrames(stream);
  const owner = new SerialPi(d,site);
  let task, confirmed = true;
  try {
    for (let generation = 1; generation <= d.fuel; ++generation) {
      const {value:request,done} = await frames.next();
      if (done && generation > 1) break;
      replyCheck(request?.type === 'begin' && request.generation === generation &&
                 integer(request.remaining,d.turn) && request.remaining > 0);
      // The two processes may have different time origins. Never move
      // the local cutoff later after waiting for the prompt frame.
      owner.turnDeadline = Math.min(instant()+request.remaining,site.cutoff ?? Infinity);
      remainingTime(owner.turnDeadline,d.turn);
      await send({type:'ready',generation});
      const {value:body} = await frames.next();
      replyCheck(body?.type === 'prompt' && body.generation === generation &&
                 integer(body.remaining,request.remaining) && body.remaining > 0);
      owner.turnDeadline = Math.min(owner.turnDeadline,instant()+body.remaining);
      checkedBytes(body.prompt,MAX_TEXT);
      replyCheck(typeof body.prompt === 'string');
      remainingTime(owner.turnDeadline,d.turn);
      let writing = Promise.resolve();
      function emit(point) {
        const frame = {...encodePoint(point),generation};
        writing = writing.then(() => send(frame));
        writing.catch(() => task?.cancel());
      }
      task = providerTurn(d,body.prompt,site,emit,owner);
      const terminal = await task.done;
      emit(terminal);
      await writing;
      confirmed = await task.closed;
      task = null;
      if (!confirmed || terminal.tag) break;
    }
  } finally {
    if (task) {
      task.cancel();
      await task.closed;
    }
    confirmed = await owner.close() && confirmed;
  }
  return confirmed;
}

async function piChild(image,argv) {
  let watch, limitTimer, isProbe = false, pendingOut = Promise.resolve();
  let generation = 0;
  const emit = point => (pendingOut = pendingOut.then(() => frameWriteAsync(point)));
  const exitNow = () => {
    clearInterval(watch);
    clearTimeout(limitTimer);
    try { process.stdin.destroy(); } catch {}
    process.exit(1);
  };
  process.once('SIGTERM',exitNow);
  try {
    try { isProbe = JSON.parse(process.env.PARLEY_PI).probe === true; } catch {}
    const {paths,d,probe,cap,until,parent} = childSite(image,process.env.PARLEY_PI,2);
    isProbe = probe;
    if (!probe && d.fuel > 1) generation = 1;
    permitted(process.env.PI_OFFLINE === '1');
    // Exit if the launcher dies. Its own cleanup can no longer run.
    watch = setInterval(() => { if (process.ppid !== parent) exitNow(); },25);
    watch.unref?.();
    // The serial window already contains all cleanup allowances.
    const hardLimit = generation ? until : until + Math.max(d.grace,500);
    limitTimer = setTimeout(exitNow,Math.max(0,Math.floor(hardLimit-instant())));
    limitTimer.unref?.();
    permitted(!d.mode && argv.length === 5 && argv[1] === String(cap) &&
              argv[2] === paths.root.path && argv[3] === paths.sdk.path);
    const request = globalThis.fetch.bind(globalThis);
    globalThis.fetch = async () => fail('Denied');
    const site = {...await installedProvider(2,paths.sdk.path),paths,root:paths.root.path,request,
      home:paths.home.path,sandbox:0,retries:0,extraPrompts:0,cutoff:until};
    checkSite(d,site);
    if (!probe && d.fuel > 1) {
      apiKey('OPENAI_API_KEY');
      const ok = await piDialogChild(d,site,process.stdin,point => {
        if (point.type === 'R') generation = point.generation+1;
        return emit(point);
      });
      await pendingOut;
      process.exit(ok ? 0 : 1);
    }
    const data = await inputBytes(process.stdin,probe ? 0 : MAX_TEXT);
    if (probe) {
      const ac = new AbortController();
      const probeTimer = setTimeout(() => ac.abort(new Refusal('TimedOut')),
        Math.max(0,Math.floor(until-instant())));
      const cleanup = [];
      try {
        await openPiSession({d,signal:ac.signal,
          alive() { if (ac.signal.aborted || instant() >= until) fail('TimedOut'); },
          onClose:fn => cleanup.push(fn)},site);
        if (ac.signal.aborted || instant() >= until) fail('TimedOut');
        apiKey('OPENAI_API_KEY');
      } finally {
        clearTimeout(probeTimer);
        for (const fn of cleanup.reverse()) await drain(fn);
      }
      await emit(encodePoint({type:'R',tag:0,bytes:new Uint8Array(),counts:noCounts()}));
    } else {
      apiKey('OPENAI_API_KEY');
      const t = providerTurn(d,text(data,'MalformedReply'),site,v => { void emit(encodePoint(v)); });
      // The terminal is fixed before cleanup, so deliver it first.
      await emit(encodePoint(await t.done));
      const confirmed = await t.closed;
      await pendingOut;
      // An SDK handle must not hold the process open after cleanup.
      process.exit(confirmed ? 0 : 1);
    }
  } catch (e) {
    const code = classify(e);
    if (isProbe && ['UnsupportedHost','UnsupportedDeadline','UnaccountedWork','Expired'].includes(code))
      await emit({type:'P',preflight:code}).catch(() => {});
    else {
      const fault = providerFault(code);
      await emit(generation ? {...fault,generation} : fault).catch(() => {});
    }
  } finally {
    clearInterval(watch);
    clearTimeout(limitTimer);
    process.off('SIGTERM',exitNow);
    await pendingOut.catch(() => {});
  }
  return 0;
}

/* FIFO publication gives terminal records a single order across all
   branches. The queue owns its bytes, including those for terminals.
   Neither a cancelled lease nor a late close can target a reused slot. */
class ProviderQueue {
  constructor(job,cap) {
    this.job = job;
    this.cap = cap;
    this.sites = new Map();
    this.mail = new Array(job.m.events + job.m.p);
    this.payload = room(job.m.replyBytes);
    this.head = this.tail = this.offset = 0;
    this.running = new Map();
    this.retiring = new Set();
    this.uncertainRead = this.uncertainWrite = false;
  }

  publish(lease,point) {
    const slot = this.job.owner(lease);
    if (!this.job.active || !slot) return;
    if (this.tail >= this.mail.length) fail('BadRecord');
    if (point.bytes) {
      // For each lease the consumed preview is a prefix of the reserved
      // notice area. A snapshot can only move that prefix left. FIFO
      // consumption never overwrites a later, unread notice.
      const event = point.type === 'E';
      const start = event ? slot.queued : this.offset;
      const target = event ? slot.preview : this.payload;
      const end = start + point.bytes.length;
      record(end <= target.length);
      const bytes = target.subarray(start,end);
      bytes.set(point.bytes);
      if (event) slot.queued = end;
      else this.offset = end;
      point = {...point,bytes};
    }
    this.mail[this.tail++] = {lease,point,terminal:point.type === 'R',stop:false};
    this.wake?.();
  }

  checkStart(d,nextStarted) {
    const site = this.sites.get(d);
    if (!site || nextStarted > this.cap) fail('UnaccountedWork');
    for (const other of this.running.values()) {
      if (d.mode || other.mode) fail('Denied');
    }
    return site;
  }

  start(lease,d,prompt,session) {
    const site = this.checkStart(d,this.job.started);
    const entry = {mode:d.mode};
    this.running.set(lease,entry);
    const begin = () => {
      if (this.running.get(lease) !== entry) return;
      const notify = v => this.publish(lease,v);
      if (this.uncertainWrite || (d.mode && this.uncertainRead)) {
        notify(providerFault('Denied'));
        return;
      }
      if (d.fuel > 1 && session.count === 1) session.provider = new SerialPi(d,site);
      const task = providerTurn(d,prompt,site,notify,session.provider);
      entry.task = task;
      task.done.then(notify,() => notify(providerFault('Transport'))).catch(() => {
        this.job.error ??= new Refusal('AdapterFailure');
        this.wake?.();
      });
    };
    /* A ready write must not overlap even the teardown of its predecessor.
       A read following a write observes the settled workspace. */
    const barriers = [];
    for (const prior of this.retiring) {
      if (d.mode || prior.mode) barriers.push(prior.task.closed);
    }
    if (barriers.length) {
      Promise.all(barriers).then(begin).catch(() => {
        try { this.publish(lease,providerFault('Denied')); }
        catch {
          this.job.error ??= new Refusal('AdapterFailure');
          this.wake?.();
        }
      });
    } else begin();
  }

  async next() {
    for (;;) {
      if (this.job.error) throw this.job.error;
      while (this.head < this.tail) {
        const item = this.mail[this.head];
        this.mail[this.head++] = undefined;
        if (!this.job.owner(item.lease)) continue;
        return item;
      }
      await new Promise(resolve => { this.wake = resolve; });
      this.wake = null;
    }
  }

  retire(lease,stop) {
    const entry = this.running.get(lease);
    this.running.delete(lease);
    if (!entry?.task) return;
    this.track(entry);
    if (stop) entry.task.cancel();
  }

  track(entry) {
    this.retiring.add(entry);
    const remove = confirmed => {
      if (!confirmed) {
        if (entry.mode) this.uncertainWrite = true;
        else this.uncertainRead = true;
      }
      this.retiring.delete(entry);
    };
    entry.task.closed.then(remove,() => remove(false));
  }

  closeSession(session) {
    if (session.provider) this.track({mode:session.d.mode,task:{closed:session.provider.close()}});
  }

  async settle() {
    await Promise.all(Array.from(this.retiring,entry => entry.task.closed));
  }
}

export async function prepareProviders(image,args,cap,resolve,caps = environment()) {
  requireJspi(globalThis.WebAssembly);
  valid(images.has(image));
  const m = image.manifest;
  if (!integer(cap,64) || !cap || cap < m.p) fail('UnaccountedWork');
  const inputs = preflight(m,args,caps);
  const job = new Execution(image,null,inputs);
  const queue = new ProviderQueue(job,cap);
  /* ACP lacks policy evidence and the Codex relay is ephemeral. Check
     the whole image before resolving even an earlier one-shot site. */
  for (const d of job.table.values())
    if (d.fuel > 1) permitted(d.provider === 2 && !d.mode);
  /* Check every reachable site, including later continuations, before
     telling the supervisor that any prompt can be issued. */
  for (const [offset,d] of job.table) {
    Object.freeze(d);
    const site = await resolve(d,offset);
    checkSite(d,site);
    queue.sites.set(d,site);
  }
  job.providers = queue;
  return job;
}

/* One instance, one execution, one private table. A generation never
   wraps because P bounds the total number of successful starts. The
   adapter never enters the instance. Only wait can suspend Wasm. */
class Execution {
  #offer = null;
  #sessions = new Map();
  #next = null;

  constructor(image, turns, args) {
    this.m = image.manifest;
    const m = this.m;
    this.turns = turns;
    this.started = this.events = this.terminals = this.cancelled = this.live = 0;
    this.usedEvents = this.usedReplies = this.usedBytes = 0;
    this.opened = this.closed = this.reused = this.sessionBytes = 0;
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
      if (!this.active || this.error || this.#offer) return -1;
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

  /* A successful terminal makes one private successor possible. The
     generated continuation must request it at the same site before
     any other site, scheduling decision or exit. A retired site can
     never open again, even if its provider and prompt match. */
  #close(session) {
    if (!session || session.closed) return;
    session.closed = true;
    ++this.closed;
    this.providers?.closeSession(session);
  }

  #finishPending() {
    const prior = this.#next;
    this.#next = null;
    this.#close(prior);
  }

  start(off, len, ptr) {
    if (!this.active || this.error || !this.#claim('start', off, len, ptr) ||
        len !== DESCRIPTOR || !this.table.has(off)) return -1;
    const m = this.m, mem = this.mem, d = this.table.get(off);
    if (this.#next?.d !== d) this.#finishPending();
    const prior = this.#sessions.get(d);
    if (prior && (prior !== this.#next || prior.closed || prior.count >= d.fuel)) return -1;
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
    const turn = this.providers ? {id:this.started+1,cleanup:0} :
      this.turns.find(t => !t.used && t.prompt === prompt &&
      t.agent.provider === d.provider && t.agent.mode === d.mode && t.agent.model === d.model);
    if (!turn) fail('MockWorld');
    const slot = this.slots[index];
    if (slot.generation >= m.p) return -1;
    if (this.providers) this.providers.checkStart(d,this.started+1);
    if (d.fuel > 1) {
      this.sessionBytes += MAX_TEXT + d.reply;
      if (this.sessionBytes > m.sessionBytes) return -1;
    }
    const session = prior ?? {d,count:0,closed:false};
    if (prior) ++this.reused;
    else {
      this.#sessions.set(d,session);
      ++this.opened;
    }
    this.#next = null;
    ++session.count;
    const lease = (++slot.generation) * 256 + index + 1;
    turn.used = true;
    Object.assign(slot, {lease, turn, d, session, start:this.now, at:0, ready:false, failed:false,
                         used:0, queued:0,
                         preview:this.provisional.subarray(this.usedBytes, this.usedBytes+bytes)});
    ++this.started;
    ++this.live;
    this.usedEvents += d.count;
    this.usedReplies += d.reply;
    this.usedBytes += bytes;
    if (this.providers) {
      this.providers.start(lease,d,prompt,session);
      return lease;
    }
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
    this.#finishPending();
    if (this.providers) {
      this.chosen = await this.providers.next();
      this.now = Math.ceil(performance.now()-this.epoch);
      return 2 * this.chosen.lease + Number(this.chosen.terminal);
    }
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


  retire(s, stop, success = false) {
    const grace = stop ? Math.min(s.d.grace, s.turn.cleanup) : 0;
    const settled = this.now + grace;
    const lease = s.lease;
    if (this.chosen?.lease === s.lease) this.chosen = null;
    s.lease = 0;
    --this.live;
    this.providers?.retire(lease,stop);
    if (success && s.session.count < s.d.fuel) this.#next = s.session;
    else this.#close(s.session);
    s.session = null;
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
      this.retire(s, stop, point.tag === 0);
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
    this.#finishPending();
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
    this.#finishPending();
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
    const charged = this.providers ? Math.ceil(performance.now()-this.epoch) :
      this.settled + 2 + this.inputCost + 2 * this.started + this.events + Math.ceil(m.steps / 1000);
    record(charged <= m.w && !this.live && this.opened === this.closed &&
           this.terminals + this.cancelled === this.started);
    return {status, output, charged, started:this.started, events:this.events,
            terminals:this.terminals, cancelled:this.cancelled, preview:this.preview,
            finished:this.finished, stamp:this.stamp, settled:this.settled};
  }

  async run() {
    if (this.used) fail('Reentry');
    this.used = this.active = true;
    if (this.providers) this.epoch = performance.now();
    let first = null, result;
    try {
      const ptr = await this.enter();
      if (ptr < 0 || this.error) {
        if (this.error instanceof Refusal &&
            ['MockWorld','Denied','UnaccountedWork'].includes(this.error.code)) throw this.error;
        fail('AdapterFailure');
      }
      result = this.result(ptr);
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
      for (const session of this.#sessions.values()) {
        try { this.#close(session); }
        catch { teardown ??= new Refusal('AdapterFailure'); }
      }
      this.#next = null;
      if (this.providers) {
        try { await this.providers.settle(); }
        catch { teardown ??= new Refusal('AdapterFailure'); }
      }
      if (!first && teardown) throw teardown;
    }
    // A terminal fixes the answer before cleanup. The elapsed time
    // charged to the host also includes every pending session close.
    if (this.providers) {
      result.charged = Math.ceil(performance.now()-this.epoch);
      if (result.charged > this.m.w) fail('Expired');
    }
    return result;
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


/* A mock world is a bounded regular input, never a pipe or command. */
function worldFile(path) {
  return readRegularFile(path,MAX_SOURCE,'MockWorld');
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
    const children = new Map();
    const killTracked = () => {
      for (const [pid,grp] of children) {
        if (grp) { try { process.kill(-pid,'SIGKILL'); continue; } catch {} }
        try { process.kill(pid,'SIGKILL'); } catch {}
      }
      children.clear();
    };
    const timer = setTimeout(() => finish('Expired'), ms);
    function finish(code, result) {
      if (closed) return;
      closed = true;
      clearTimeout(timer);
      killTracked();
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
        if (message?.child) {
          if (closed) {
            if (message.active && message.pid > 0) {
              if (message.group) { try { process.kill(-message.pid,'SIGKILL'); return; } catch {} }
              try { process.kill(message.pid,'SIGKILL'); } catch {}
            }
            return;
          }
          if (message.active && message.pid > 0) children.set(message.pid,!!message.group);
          else children.delete(message.pid);
          return;
        }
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
    const {live,args,world} = workerData;
    // The worker has its own timeOrigin. Subtract worker boot and
    // openWorkflow time before anchoring the cutoff on its clock.
    if (live) {
      const remaining = Math.floor(live.budget - performance.now());
      if (remaining <= 0) fail('Expired');
      live.cutoff = instant() + remaining;
    }
    const job = live ? await prepareProviders(image,args,live.cap,
      (d,offset) => liveSite(live,d,offset)) : prepare(image,world,args);
    const {p, w} = image.manifest;
    if (live && live.cutoff-instant() < w-20000) fail('UnsupportedDeadline');
    const permission = new Promise(resolve => parentPort.once('message', resolve));
    parentPort.postMessage({ready:true, p, w, hash:moduleSHA384});
    if (await permission !== 'run') fail('AdapterFailure');
    const result = await job.run();
    parentPort.postMessage({done:true, output:result.output, status:result.status});
  } catch (err) { parentPort.postMessage({error:safeCode(err)}); }
}

/* Enter a relay only for a ticket naming this module and this parent.
   Otherwise an ambient variable could turn ordinary arguments into a
   relay. Deno may refuse the environment read, which is no ticket. */
function relayTicket(name) {
  try {
    const raw = process.env[name];
    if (typeof raw !== 'string' || raw.length > 16384) return false;
    const t = JSON.parse(raw);
    return object(t) && t.hash === moduleSHA384 && t.parent === process.ppid;
  } catch { return false; }
}

async function launch() {
  const start = performance.now();
  const image = await openWorkflow(wasmBase64, moduleSHA384);
  const m = image.manifest;
  const argv = isDeno ? Deno.args : process.argv.slice(2);
  if (!isDeno && argv[0] === 'exec' && argv[1] === '--experimental-json' &&
      relayTicket('PARLEY_CODEX')) return codexChild(image,argv);
  if (argv[0] === '--live' && argv[4] === '--pi-child' && argv.length === 5 &&
      relayTicket('PARLEY_PI')) return piChild(image,argv);
  const {args,live,worldPath} = invocation(argv,m.p);
  preflight(m, args, environment());
  const world = worldPath === null ? new Uint8Array(0) : worldFile(worldPath);
  if (live) {
    checkLiveHost();
    live.paths = hostRoots(live.workspace,live.installation,fileURLToPath(import.meta.url));
    live.budget = Math.floor(m.w-250-(performance.now()-start));
    if (live.budget <= 0) fail('Expired');
  }
  const output = room(m.output);
  /* Keep a final 100 ms for worker shutdown and the bounded output.
     Host support assumes responsive I/O and supervisor scheduling. */
  const ms = m.w - Math.ceil(performance.now() - start) - 100;
  if (ms <= 0) fail('Expired');
  const result = await supervise(new URL(import.meta.url), {world, args, live}, ms, msg => {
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
