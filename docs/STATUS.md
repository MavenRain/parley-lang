# parley-lang status

S12 adds an [offline counter](MEASUREMENT.md) for agent requests and
attempts, settled payments and active projects. All three external
measures lack source data for the S11 review period.
S11 adds an [offline service](SERVICE.md) and
[discovery and funding drafts](../llms.txt). Test prices have no
monetary value. The registry draft is unpublished.
S10 checks [four prompt workflows](PORTS.md) offline and proposes
[two global rules](RULES.md) for the user to review and install.
S9 adds [canonical formatting and JSON reports](TOOLS.md), a
[checked skill](../SKILL.md) and a [token comparison](TOKENS.md).
S8 adds [guarded dialogs](DIALOG.md) and an [MCP server](MCP.md).
Workflows use [provider adapters](PROVIDERS.md) in
[one executable with embedded Wasm and JSPI](WORKFLOW.md)
on top of [Task paths and the source oracle](TASK.md),
[checked data](DATA.md), [storage](STORAGE.md) and the
[Cubical kernel and scalar target](KERNEL.md). Run `make check` offline.
See [validation](VALIDATION.md) for results,
[the host matrix](../formers/tcc-wasm.md) for F1 to F15 and
[the plan](PLAN.md#9-slices) for the approved order.

## Working now

- TinyCC builds the checker, normalizer, IR interpreter, scalar Wasm
  writer, workflow compiler and single-file packager. Programs can define
  checked cells, cocells, paths, scalar entries and workflow `Entry`
  targets. The embedded domain still includes the kit sample.
- S2 proves bounds for the finite scalar ABI. It rejects unproved
  arithmetic, runtime closures, branching runtime folds and unbounded
  loops. It checks each generated module against the admitted IR.
- `langc add` checks one batch in a stable snapshot. Equal-type
  replacements reuse dependent derivations and replay conversion, path,
  scalar, Task and S6 workflow obligations. Type changes require a
  complete repair. Name and graph queries, metadata rename, diagnostics
  and snapshot copies work offline.
- S4 checks B1 to B5 and Event data. Local evaluation covers UTF-8,
  limits, optional usage, final text, finite cell decoding, permission
  modes and all eight faults. Storage tracks data in terms, types and
  laws.
- S5 checks the nine B6 path cells and B8 entries. `langc mock`
  runs local schedules with scoped observers, deadline faults and
  cancellation. `langc bounds` reports P and virtual W.
- S6 compiles a checked `Entry` to one `NAME.mjs` containing validated
  Wasm with fixed memory, a checked manifest, a fixed launcher and a
  mock adapter for pinned Node and Deno. Only `wait` suspends via
  `WebAssembly.Suspending`, `run` is wrapped with `WebAssembly.promising`,
  `NoJspi` precedes effects, a separate parent supervises expiry and
  `langc scan` inspects the exact module bytes without running JS.
- S8 checks guarded steps, static fuel, per-turn observers and replay.
  `converse` returns replies in order on success. `watchDialog` can
  also retain one summary per terminal. Sessions are private and close
  on every exit. The offline `langc mcp` loop exposes nine checked
  compiler and storage tools.
- `fmt --check` checks the spelling without writing a file.
  `check --json` reports progress and the first repair hint on a refusal.
  It lists P and W for every admitted Entry on success. The offline
  gate compares source, storage, bounds, executable bytes and mock runs
  before and after formatting.
- The [S1 probes](../probe/CAPABILITY.md) still test JSPI locally and
  SQLite on a disposable database. The CLI uses the same SQLite build.
- `make check-ports` compares the [ranked examples](CORPUS.md#ranked-s10-ports)
  with an independent model and deterministic mock replies. The section
  round requires a split. Its 96 possible attempts exceed 64 per Entry.
  The split preserves per-section results and changes elapsed time.
- `make check-service` compares HTTP messages on stdio against
  `check --json`, `find` and `bounds`. The explicit fixture accepts a
  route-specific proof. The default only quotes or refuses. The graph
  is read-only, selected at startup and reopened for each lookup.
- `make check-measure` checks the counting laws and reproduces the
  review and fixture reports. The standalone counter reads a bounded
  extract from stdin. It collects no data from Parley or its clients.

The default and `--mock` stay offline. The capped launcher supports
Codex under both profiles and tool-free Pi in ReadOnly on the pinned
host. ACP lacks a verified policy. Pi cannot enforce WorkspaceWrite.
Those combinations refuse before sending. The S1 allowance closed
after one Codex turn. S7 through S12 used zero live prompts. Serial reuse
requires tool-free ReadOnly Pi. Other multi-turn sites refuse before
dispatch. Any live check needs fresh approval and a cap.

## R1 by slice

| Obligation | Scope and next check |
|---|---|
| E-1, E-2 | S2 checks the scalar fragment. S6 verifies workflow register bounds, fixed memory, unsigned guards, byte-level scanner controls and WABT disassembly with no forbidden opcodes. Recheck each later extension. |
| E-3 | S6 checks `NoJspi` with each JSPI API absent, `WebAssembly.promising` and `WebAssembly.Suspending` boundaries, promise rejection draining, throw catching, offer validation and recursive reentry on Node and Deno. S7 adds real adapters. |
| E-4 | S4, S5 and S6 cover all eight Fault arms and five Reason values in source evaluation, mock turns and Wasm delivery records. S7 checks real provider fault mapping. |
| E-5 | S5 and S6 check finite budgets, mock deadlines, bounded Wasm counters, preflight, parent expiry and unaccounted work. S7 adds a live cap, child cutoffs and retry controls. S8 adds fuel and bounded serial steps. S9 compares `check --json` with `bounds` and both launchers. |
| E-6 | S5 through S7 test scoped cancellation, bounded loser cleanup, late records, stale slot generations and drained rejections. S7 also refuses interference after a failed close. S8 adds dialog sessions. |
| E-7 | S5 and S6 check reservations, input and output caps, fixed memory up to 32 MiB, stack, locals and work limits. S7 tests bounded wire and delivery buffers and `Over` without partial payloads. S8 charges retained session payloads and observer work. |
| E-8 | S6 enforces private turn slot ownership and finite generations. S8 checks stream and session ownership, generations and closing for dialogs. |
| E-9 | S4 defines text and decoding. S6 validates UTF-8, tags, spans, offsets, u32/u64 conversions and missing vs measured-zero usage across the Wasm boundary. S7 tests split UTF-8 and adapter payloads. S8 covers dialog input. |
| E-10 | Closed for the S3 CLI. The gate checks on-disk rollback, isolation and failures with the pinned single-thread SQLite, including workflow and dialog replay. MCP tests use the same checked transactions. Recheck serialization and recovery for any new host. |
| E-11 | S6 reports supervised expiry, output failures and catchable host errors with distinct exit codes. Loss of the host or forced termination is outside R1. |

The user still chooses prices, payee, facilitator,
channels and any AgentFund milestone. Keep funding account-wide and
wait for separate listing approval.
