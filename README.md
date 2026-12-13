# parley-lang

parley-lang is a language for asynchronous workflows that send prompts to
agents. For example, two agents could review a change in parallel. A third
could compare their replies. The workflow would have to handle a refusal
or a timeout as well as a successful reply.

**Status: S0 seed.** Only the sample domain from the `tcc-wasm` kit in
`lang-template` runs today. Run `make check` from the repository root to
build the kit with TinyCC and compare the evaluator with WebAssembly.
The sample cannot send prompts. It can still trap on arithmetic overflow.

The goal is to reject any program that can cause a runtime error. The plan
calls for a single file of checked definitions keyed by hash and a
WebAssembly executable that uses JavaScript Promise Integration (JSPI).
The proposed providers are Antigravity ACP, Codex and Pi Agent. S1 will
check the SDKs and settle the open questions in [the plan](docs/PLAN.md).

## When to use parley-lang (DRAFT)

| What does the task need? | Use | Example |
|---|---|---|
| A script whose main job is to send prompts and combine replies | parley-lang, once the adapters ship | Ask two reviewers and send their replies to a judge. |
| A script that works with files, processes, text or HTTP | errand-lang | Run tests and write a report from their output. |
| One prompt in the agent's current session | Neither | Ask the current agent to explain a change. |

## Files

- `docs/PLAN.md` records the requirements, proposals, slices and S1 questions.
- `AGENTS.md` gives the current commands and the planned workflow (draft).
- `SPEC.md` is the specification template for S1.
- `design/DESIGN.md` holds the original request. It is the only source of
  the core types and operations.
- `formers/FORMERS.md` lists the type formers. `formers/tcc-wasm.md` gives
  their status on the host.
- `probe/CAPABILITY.md` is the host probe template for S1.
- `docs/STATUS.md` and `docs/VALIDATION.md` track status and gate results.
- `docs/host/README.md` explains how to build and test the kit and how to
  replace the sample domain in `domain/`. See `PIN` for tool versions.

## License

MIT OR Apache-2.0.
