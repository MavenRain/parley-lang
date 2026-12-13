# parley-lang

parley-lang is a language for asynchronous workflows that send prompts to
agents. For example, two agents could review a change in parallel. A third
could compare their replies. The workflow would have to handle a refusal
or a timeout as well as a successful reply.

**S1 covers the specification and probes.** Only the sample domain from
the `tcc-wasm` kit in `lang-template` runs today. Use `make check` from
the repository root to build the kit with TinyCC, compare the evaluator
with WebAssembly and run the offline JSPI and SQLite probes.
The sample cannot send prompts. It can still trap on arithmetic overflow.

The goal is to reject any program that can cause a runtime error. The plan
calls for a single file of checked definitions keyed by hash and a
WebAssembly executable that uses JavaScript Promise Integration (JSPI).
The target is one JavaScript module with embedded Wasm for Node and Deno.
The planned providers are Antigravity ACP, Codex and Pi. The S1 probes
do not install the adapters. See [PIN](PIN) for the required tools.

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
- `docs/host/README.md` is the upstream `tcc-wasm` kit reference
  (language, CLI, IR and Wasm layout; use the root `Makefile` commands in
  `AGENTS.md` instead of its `hosts/tcc-wasm` template paths). See
  `domain/README.md` for replacing the sample domain in `domain/` and
  `PIN` for tool versions.

## License

MIT OR Apache-2.0.
