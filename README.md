# parley-lang

parley-lang is a language for asynchronous workflows that send prompts to
agents. For example, two agents could review a change in parallel. A third
could compare their replies. The workflow would have to handle a refusal
or a timeout as well as a successful reply.

**S4 checks and evaluates workflow data offline.** It can decode a
reply into a checked cell and store definitions and proofs in SQLite.
Only bounded scalar entries run on Wasm. They cannot send prompts.
Run `make check` from the repository root to build with TinyCC, compare
source evaluation, the IR interpreter and WebAssembly on Node and Deno,
and run the offline JSPI and SQLite probes. See [PIN](PIN) for tools.

```text
make build
build/langc check examples/entries.lang
build/langc eval examples/entries.lang addPrice 19 23
build/langc eval examples/entries.lang addPrice 18446744073709551615 1
build/langc build examples/entries.lang -o build/entries.wasm
node test/run-wasm.mjs build/entries.wasm addPrice 19 23
```

The two evaluations print `42` and `none`. The host prints `42`.
`addPrice` and `scale` return `Option Nat`. A trap fails the gate even
if both engines agree. See [the kernel and safety rules](docs/KERNEL.md)
for proof obligations, refusals and limits.

## Decode a local value

```text
build/langc check test/s4/decode.lang
build/langc eval test/s4/decode.lang short
build/langc eval test/s4/decode.lang missingField
build/langc abi test/s4/text.lang
```

The two values are `Ok Review DecodeFault skip` and
`Err Review DecodeFault WrongShape`. Both evaluate successfully.
The ABI lists only `observedBytes nat`. See [checked data](docs/DATA.md)
for the codec, limits, usage fields and supported operations.

## Store a checked graph

Use a fresh path under `build` for this example. Without `--db PATH`,
the storage commands use `parley.db` in the current directory.

```text
build/langc --db build/demo.db add test/s3/graph.lang
build/langc --db build/demo.db callers seed
build/langc --db build/demo.db add test/s3/change.lang
build/langc --db build/demo.db type via
build/langc --db build/demo.db find Nat
```

The second add checks one declaration and rehashes four dependents.
It replays a law and checks the scalar bounds. A failed proof leaves
the previous graph in place. See [storage](docs/STORAGE.md) for rename,
impact queries, repair, diagnostics and portable snapshots.

The goal is to reject any program that can cause a runtime error. The
planned executable uses JavaScript Promise Integration (JSPI).
The target is one JavaScript module with embedded Wasm for Node and Deno.
The planned providers are Antigravity ACP, Codex and Pi. The S1 probes
do not install the adapters.

## When to use parley-lang (DRAFT)

| What does the task need? | Use | Example |
|---|---|---|
| A script whose main job is to send prompts and combine replies | parley-lang, once the adapters ship | Ask two reviewers and send their replies to a judge. |
| A script that works with files, processes, text or HTTP | errand-lang | Run tests and write a report from their output. |
| One prompt in the agent's current session | Neither | Ask the current agent to explain a change. |

## Files

- [PLAN](docs/PLAN.md) records the requirements, S1 rulings and slices.
- [CORPUS](docs/CORPUS.md) ranks ports and gives mock schedules.
- `AGENTS.md` gives the current commands and the planned workflow (draft).
- [SPEC](SPEC.md) gives the contract and its remaining open items.
- `design/DESIGN.md` holds the original request. It is the only source of
  the core types and operations.
- `formers/FORMERS.md` lists the type formers. `formers/tcc-wasm.md` gives
  their status on the host.
- [CAPABILITY](probe/CAPABILITY.md) reports the host and SDK checks.
- `docs/STATUS.md` and `docs/VALIDATION.md` track status and gate results.
- [Domain](domain/README.md) describes the checked prelude and sample.
  `docs/host/` records the older upstream `tcc-wasm` kit for comparison.

## License

MIT OR Apache-2.0.
