// Native JSPI conformance test. The only import resolves a local promise.
import assert from "node:assert/strict"
import { readFileSync } from "node:fs"

const { Suspending, promising } = WebAssembly
const deno = globalThis.Deno
const args = deno ? deno.args : process.argv.slice(2)
if (args.length < 1 || args.length > 2 || !args[0] ||
    (args.length === 2 && args[1] !== "NoJspi" && args[1] !== "Resumed")) {
  console.error("usage: probe/jspi.mjs WASM [NoJspi|Resumed]")
  if (deno) deno.exit(2)
  else process.exit(2)
}
const [file, expected] = args
if (deno) {
  console.log("Deno", deno.version.deno, deno.build.arch)
  assert.equal(deno.version.deno, "2.9.8")
} else {
  console.log(process.execPath, process.version, process.arch)
  assert.equal(process.version, "v23.10.0")
}
console.log("typeof WebAssembly.Suspending =", typeof Suspending)
console.log("typeof WebAssembly.promising =", typeof promising)

async function probe() {
  if (typeof Suspending !== "function" || typeof promising !== "function")
    return "NoJspi"

  const trace = []
  const wait = new Suspending(async x => {
    trace.push("entered")
    await Promise.resolve()
    trace.push("resolved")
    return x + 1
  })
  const { instance } = await WebAssembly.instantiate(
    readFileSync(file), { local: { wait } })
  const result = promising(instance.exports.entry)(40)
  assert.ok(result instanceof Promise)
  assert.deepEqual(trace, ["entered"])
  trace.push("suspended")
  const value = await result
  trace.push("resumed")
  assert.deepEqual(trace, ["entered", "suspended", "resolved", "resumed"])
  assert.equal(value, 42)
  console.log(trace.join(" "), value)
  return "Resumed"
}

const status = await probe()
console.log(status)
if (expected !== undefined) {
  assert.equal(status, expected)
  const kind = expected === "Resumed" ? "function" : "undefined"
  assert.equal(typeof Suspending, kind)
  assert.equal(typeof promising, kind)
}
