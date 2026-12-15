// Host for the S2 scalar ABI of a compiler-checked module.
// Check the whole request before instantiation. An engine trap fails the run.
// Usage: node test/run-wasm.mjs FILE NAME [ARGS...]
//        node test/run-wasm.mjs FILE -   (one `NAME [ARGS...]` line on stdin per call)
import { readFileSync } from "node:fs";

const [file, name, ...args] = process.argv.slice(2);
if (file === undefined || name === undefined) {
  process.stderr.write("usage: node test/run-wasm.mjs FILE NAME [ARGS...] | FILE -\n");
  process.exit(2);
}
const limit = 1n << 64n;

function requireHost(test, code) {
  if (!test) throw new Error(code);
}

function bound(type) {
  if (type === "nat") return limit;
  if (type === "flag") return 2n;
  requireHost(/^fin[1-9][0-9]{0,19}$/.test(type), "HOST_ABI");
  const n = BigInt(type.slice(3));
  requireHost(n < limit, "HOST_ABI");
  return n;
}

function signatures(module) {
  const parts = WebAssembly.Module.customSections(module, "parley.abi");
  requireHost(parts.length === 1 && WebAssembly.Module.imports(module).length === 0, "HOST_ABI");
  const entries = WebAssembly.Module.exports(module);
  let text;
  try {
    text = new TextDecoder("utf-8", { fatal: true }).decode(parts[0]);
  } catch {
    throw new Error("HOST_ABI");
  }
  const lines = text.split("\n");
  requireHost(lines.pop() === "" && lines.length === entries.length, "HOST_ABI");
  const table = new Map();
  lines.forEach((line, i) => {
    const [entry, result, ...params] = line.split(" ");
    requireHost(entries[i].kind === "function" && entries[i].name === entry &&
      !table.has(entry) && params.length <= 16 && /^(option-)?(nat|flag)$/.test(result), "HOST_ABI");
    table.set(entry, {
      optional: result.startsWith("option-"),
      isFlag: result.endsWith("flag"),
      bounds: params.map(bound),
    });
  });
  return table;
}

function prepare(table, [entry, ...words]) {
  const type = table.get(entry);
  requireHost(type && words.length === type.bounds.length, "HOST_ARGS");
  const params = words.map((word, i) => {
    requireHost(/^[0-9]{1,20}$/.test(word), "HOST_ARGS");
    const n = BigInt(word);
    requireHost(n < type.bounds[i], "HOST_ARGS");
    return n;
  });
  return { entry, type, params };
}

function call(exports, { entry, type, params }) {
  const out = exports[entry](...params);
  if (type.optional) {
    requireHost(Array.isArray(out) && out.length === 2, "HOST_RESULT");
    if (out[0] === 0n) {
      requireHost(out[1] === 0n, "HOST_RESULT");
      return "none";
    }
    requireHost(out[0] === 1n, "HOST_RESULT");
  }
  const word = type.optional ? out[1] : out;
  requireHost(typeof word === "bigint", "HOST_RESULT");
  const value = BigInt.asUintN(64, word);
  requireHost(!type.isFlag || value < 2n, "HOST_RESULT");
  return value.toString();
}

try {
  const bytes = readFileSync(file);
  requireHost(WebAssembly.validate(bytes), "HOST_MODULE");
  const module = new WebAssembly.Module(bytes);
  const table = signatures(module);
  requireHost(name !== "-" || args.length === 0, "HOST_ARGS");
  const raw = name === "-" ? readFileSync(0, "utf8") : "";
  const calls = name === "-"
    ? (raw === "" ? [] : (raw.endsWith("\n") ? raw.slice(0, -1) : raw).split("\n"))
        .map((line) => line.split(" "))
    : [[name, ...args]];
  const requests = calls.map((c) => prepare(table, c));
  const { exports } = new WebAssembly.Instance(module, {});
  for (const [key, type] of table) requireHost(exports[key].length === type.bounds.length, "HOST_ABI");
  process.stdout.write(requests.map((r) => call(exports, r) + "\n").join(""));
} catch (error) {
  const code = error instanceof WebAssembly.RuntimeError ? "HOST_TRAP" : error.message;
  process.stderr.write(code + "\n");
  process.exitCode = code === "HOST_ARGS" ? 2 : 1;
}
