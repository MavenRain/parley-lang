# parley-lang

parley-lang is a language for asynchronous workflows that send prompts to
agents. For example, two agents could review a change in parallel. A third
could compare their replies. The workflow would have to handle a refusal
or a timeout as well as a successful reply.

**A checked workflow builds to one JavaScript module with embedded Wasm and JSPI.**
Each `NAME.mjs` contains validated Wasm, a checked resource manifest and a fixed launcher for Node and Deno.
It bounds prompt counts, virtual time and fixed memory, decodes replies into checked cells, keeps scalar safety controls and stores checked definitions and proofs in SQLite.
The compiler, storage and offline launcher work without network access or provider SDKs.
S7 adds [provider adapters](docs/PROVIDERS.md). Live runs require explicit approval and a prompt cap. Antigravity's current policy cannot establish confinement, so its installed path refuses before sending.
S8 adds [bounded dialogs](docs/DIALOG.md) and an [offline MCP server](docs/MCP.md).
A dialog can choose its next prompt from the last successful reply.
The runner owns its private session. Only tool-free ReadOnly Pi supports
live reuse across turns.
The [project skill](SKILL.md) teaches five workflows with local mocks.
Use [`fmt` and `check --json`](docs/TOOLS.md) to review changes and bounds.
For a local client, [`langc serve`](docs/SERVICE.md) accepts HTTP messages
over stdio. Run `make check-service` to try check, signature lookup and
bounds with offline x402 fixtures. The address and prices are placeholders.
There is no payment setup or public endpoint.

Run `make check-measure` to reproduce the [S12 review and synthetic
counts](docs/MEASUREMENT.md). S11 collected no analytics. External
agent traffic, settled payments and adoption remain unknown.

Run `make check` from the repository root to build with TinyCC, compare source evaluation, the IR interpreter, scalar Wasm and workflow executables on Node and Deno, and run the offline JSPI and SQLite probes. See [PIN](PIN) for tools.

## Build and run one offline executable

Use a fresh `.mjs` output path under `build`.

```text
make build
build/langc check test/s6/workflows.lang
build/langc bounds test/s6/workflows.lang lRace
build/langc build test/s6/workflows.lang --entry lRace -o build/lRace.mjs
build/langc scan test/s6/workflows.lang lRace build/lRace.mjs
node --experimental-wasm-jspi build/lRace.mjs --mock test/s5/tie.world
env DENO_NO_UPDATE_CHECK=1 deno run --no-config --no-lock --no-remote --cached-only --no-prompt --allow-read=build/lRace.mjs,test/s5/tie.world build/lRace.mjs --mock test/s5/tie.world
```

Both engines print `P=3 W=20059ms` to stderr before any simulated prompt, write `Denied` to stdout and return 1 (`HandledFailure`).
Running without JSPI prints `NoJspi` to stderr and exits 2 before executing any prompt.
See [the offline executable guide](docs/WORKFLOW.md) for ABI 1, byte scanning, exit codes, resource limits and supervision.

## Check five workflows offline

After `make build`, run these commands from the repository root.

```text
build/langc fmt --check examples/skill/review.lang
build/langc check --json examples/skill/review.lang
build/langc mock examples/skill/review.lang retry test/s9/timeout.world
```

The format check is silent on success. The JSON report gives 39 parsed
declarations, 39 typed definitions, four laws and five Entry budgets.
The first draft times out. The retry returns `exit "Fixed" Success`.
It reserves up to two prompts and 20040 ms. The [source mock](docs/TASK.md#static-bounds)
uses virtual time. The [launcher](docs/WORKFLOW.md#resource-limits-and-o7)
also enforces an elapsed-time cutoff on supported hosts.

Run `build/langc fmt FILE` to print canonical source. Review the output
in a separate file and check it before replacing the input.

## Scalar entries and examples

```text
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

## Run a mock race

```text
build/langc check test/s5/paths.lang
build/langc bounds test/s5/turns.lang leftRace
build/langc mock test/s5/turns.lang leftRace test/s5/tie.world
build/langc mock test/s5/turns.lang watched test/s5/stream.world
build/langc mock test/s5/entry.lang each test/s5/two-inputs.world go go
build/langc mock test/s8/turns.lang twice test/s8/two.world
```

The race reserves `P=3 W=20059ms`. The schedule puts all three terminals
at the same virtual instant. Occurrence 11 wins with `Err Reply Fault Denied`
and the runner cancels the other two turns. The same outcome wins for
`rightRace` and `reorderedRace`. The observer returns the four notices
in reverse order and a separate final reply. The last command
prints `exit "complete" Success`. See [Task and mock schedules](docs/TASK.md)
for the language, how to write a world and what the bounds guarantee.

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

The goal is to reject any program that can cause a runtime error.
Provider failures use the closed Fault and Reason types. Mock runs
stay offline. No SDK, provider account or key is bundled.

## When to use parley-lang

| What does the task need? | Use | Example |
|---|---|---|
| A repeatable, bounded prompt workflow | parley-lang | Check a typed reply, retry a timeout once, race reviewers or continue a private dialog. |
| File, process, text or HTTP work | errand-lang | Run tests, collect a bounded input and write a report. |
| A direct question in the current session | Neither | Ask the current agent to explain a change. |
| Live access without approval or a supported permission policy | Neither for the live action | Stay offline with a mock schedule. |

## Files

- [PLAN](docs/PLAN.md) records the requirements, S1 rulings and slices.
- [CORPUS](docs/CORPUS.md) ranks ports and gives mock schedules.
- [PORTS](docs/PORTS.md) shows how to run the four ports and explains the split.
- [RULES](docs/RULES.md) proposes two global rules for user review.
- [AGENTS](AGENTS.md) gives project commands and testing guidance.
- [TOOLS](docs/TOOLS.md) documents canonical form, report fields, hints and exit codes.
- [TOKENS](docs/TOKENS.md) compares matched Parley, Python and Rust source.
- [SPEC](SPEC.md) gives the contract and its remaining open items.
- `design/DESIGN.md` holds the original request. It is the only source of
  the core types and operations.
- `formers/FORMERS.md` lists the type formers. `formers/tcc-wasm.md` gives
  their status on the host.
- [CAPABILITY](probe/CAPABILITY.md) reports the host and SDK checks.
- [WORKFLOW](docs/WORKFLOW.md) documents the executable format, ABI 1, preflight and supervision.
- [PROVIDERS](docs/PROVIDERS.md) describes permissions, session limits and offline evidence.
- [DIALOG](docs/DIALOG.md) shows a two-turn workflow and scoped observations.
- [MCP](docs/MCP.md) gives the local tool schemas, transport limits and a request example.
- [SERVICE](docs/SERVICE.md) gives the wire examples and [OpenAPI draft](openapi.json).
- [MEASUREMENT](docs/MEASUREMENT.md) defines the observation window, sources and counting rules.
- [llms.txt](llms.txt) links the [registry draft](server.json) and [funding draft](funding.json).
- `docs/STATUS.md` and `docs/VALIDATION.md` track status and gate results.
- [Domain](domain/README.md) describes the checked prelude and sample.
  `docs/host/` records the older upstream `tcc-wasm` kit for comparison.

## License

MIT OR Apache-2.0.
