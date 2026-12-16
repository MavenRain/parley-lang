# parley-lang status

S5 adds [Task paths and an offline runner](TASK.md) to
[checked data](DATA.md), [storage](STORAGE.md) and the
[Cubical kernel and scalar target](KERNEL.md). Run
`make check` offline. See [validation](VALIDATION.md) for results,
[the host matrix](../formers/tcc-wasm.md) for F1 to F15 and
[the plan](PLAN.md#9-slices) for the approved order.

## Working now

- TinyCC builds the checker, normalizer, IR interpreter and Wasm writer.
  Programs can define checked cells, cocells, paths and scalar entries.
  The S2 test suite (`test/s2/ua-swap.lang` and `test/s2/labelled.lang`)
  includes a transport that exchanges a pair and a labelled state transition.
  The embedded domain still includes the kit sample.
- S2 proves bounds for the finite scalar ABI. It rejects unproved
  arithmetic, runtime closures, branching runtime folds and unbounded
  loops. It checks each generated module against the admitted IR.
- `langc add` checks one batch in a stable snapshot. Equal-type
  replacements reuse dependent derivations and replay obligations.
  Type changes require a complete repair. Name and graph queries,
  metadata rename, diagnostics and snapshot copies work offline.
- S4 checks B1 to B5 and Event data. Local evaluation covers UTF-8,
  limits, optional usage, final text, finite cell decoding, permission
  modes and all eight faults. Storage tracks data in terms, types and
  laws. Only closed observations that reduce to the scalar fragment
  reach the current target. There is no data or stream ABI.
- S5 checks the nine B6 path cells and B8 entries. `langc mock`
  runs local schedules with scoped observers, deadline faults and
  cancellation. `langc bounds` reports P and virtual W. SQLite replays
  affected paths, entry limits, permissions and budgets.
- The [S1 probes](../probe/CAPABILITY.md) still test JSPI locally and
  SQLite on a disposable database. The CLI uses the same SQLite build.
  The [survey](CORPUS.md) records possible S10 ports.

There is no provider adapter or live prompt dispatch. The S1 live
allowance is closed. ACP and Pi live checks
remain blocked. S1 used one Codex turn.

## R1 by slice

| Obligation | Scope and next check |
|---|---|
| E-1, E-2 | S2 checks the scalar fragment. Recheck every new primitive, memory layout and export as its slice lands. |
| E-3 | S6 checks the JSPI launcher, missing APIs, promise rejection and reentry with mocks. S7 adds the real adapters. |
| E-4 | S4 and S5 cover all eight Fault arms and five Reason values with data and mock turns. S6 and S7 must check Wasm and adapters. |
| E-5 | The source runner checks finite task budgets, mock deadlines and scoped concurrency. S6 to S9 must verify and report bounds on actual hosts. |
| E-6 | S5 tests cancellation, cleanup and late records. Repeat on the two engines in S6, with adapters in S7 and with sessions in S8. |
| E-7 | S5 checks event and terminal quotas, input caps and the mock job tree. S6 to S9 must verify host allocation, stack and release. |
| E-8 | S8 checks stream and session ownership, generations and closing. |
| E-9 | S4 defines text and decoding. S6 to S8 test transport, adapters and session input. |
| E-10 | Closed for the S3 CLI. The gate checks on-disk rollback, isolation and failures with the pinned single-thread SQLite. Recheck serialization and recovery for any new host. |
| E-11 | Report catchable interruptions where possible in each host slice. Loss of the host or forced termination is outside R1. |

S5 starts M1. S6 covers mock Wasm and JSPI, S7 real adapters, S8
dialogs and MCP, and S9 formatting and `check --json`.
S10 drafts, S11 funding and
discovery and S12 measurement remain separate work.
