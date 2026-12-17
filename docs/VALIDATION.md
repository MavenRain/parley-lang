# Validation

Run `make check` from the repository root using [PIN](../PIN).
The gate is offline. It uses no prompts, registry or user database.

## S12 on AArch64 Darwin

Run `make check-measure` for [the evidence review](MEASUREMENT.md) and
two synthetic fixtures. The full gate includes this target.

- [Five laws](../test/s12/counts.lang) cover source admission, coverage,
  duplicate and conflicting records, traffic and project use, and payment
  states. The compiler reports 19 parsed, 11 typed and no Entry rows.
- [The C driver](../test/measuretool.c) ran the [counter](../probe/measure.c)
  67 times with 54 expected refusals and 1169 assertions. It compares both
  runs of each report against fixed bytes, checks three row orders and
  distinguishes zero, partial and missing evidence. It tests time boundaries,
  duplicate IDs, changed records, malformed and truncated inputs, failed
  streams and the separate limits of 64 rows and 3072 bytes.
- The syntax walk covered 369 files, 13 parse or lex refusals, 121 comment
  spans, 426 vectors and 7525 assertions. The new directory and seven
  files add 16 path checks and two directory checks. Reading and
  round-tripping the new source adds eight checks and its five comments
  add five more.

The [review input](../probe/s11.measure) has no observations of external
use, settlements or adoption. All external totals stay unknown. No test
made a payment or sent a live prompt.

## S11 on AArch64 Darwin

Run `make check-service` for the [local HTTP fixtures](SERVICE.md).
It is part of `make check`. No network listener, payment service or
user configuration is needed.

- [Three laws](../test/s11/admission.lang) cover route prices, the
  default refusal and the full matrix of fixture decisions. The
  [C client](../test/servetool.c) exercises the same cases with
  independent [wire vectors](../test/s11/vectors.h). It checked 158
  replies with 45 quotes, 27 successes and 86 other refusals, 35 CLI
  calls, five drafts and 5486 assertions. Payments and live prompts
  were both zero.
- Check reports match the CLI byte for byte, including R1, law and
  unsplit Task refusals. Bounds match both halves and the executable
  section pair. Find matches the CLI row order across snapshots.
  A failed update and a rolled back writer leave identical database
  bytes. A committed change is visible to the next request.
- The client tests bad framing, JSON, credentials and altered prices.
  It sends consecutive and pipelined messages, tests a closed output
  pipe and checks recovery after a bounded drain. An exact 64 KiB
  diagnostic fits. One more byte causes a complete refusal.
- The gate compares the registry draft with MCP initialization and
  all nine tool schemas. It checks local links, placeholder funding,
  OpenAPI references, inputs, examples, error codes and quotas. Public
  schema checks run separately from the gate. No listing was submitted.

## S10 on AArch64 Darwin

Run `make check-ports` for the [bounded prompt workflows](PORTS.md).
The target is part of `make check` and uses no original workflow files.

- The ports discharge 25 laws, the separate controls six and the
  comparison fixture three. [The CLI driver](../test/agenttool.c)
  ran 84 commands, six stored graph comparisons, 12 Entry budget
  comparisons and 1189 assertions. Each of three expected JSON
  refusals left no launcher and preserved all eight tables in a
  prepopulated database. They cover an open decoder, two open operands
  in a costly fold and the 96-call unsplit Entry.
- [The JSPI driver](../test/s10/workflow.mjs) checked 83 cases, four
  full section rounds and eight independent controls. Each of Node
  v23.10.0 and Deno 2.9.8 ran 12 scanned images, 142 source comparisons,
  134 observed executions, 139 launcher processes and 3112 checks.
  The normal round used 34 attempts. The maximum reached 96 across
  eight launches. No test sent a live prompt.
- [The byte reader tests](../test/flowscan.c) keep the S6 and S8
  controls. They also reject every single-byte mutation and every
  truncation of `reader` (1698 of each), `empty` (1697), `tags` (17290),
  `reverseTags` (17297) and `allEmpty` (17042).

A separate comparison against S9 commit `dbbf142e` matched both streams
and status for plain and JSON admission on all 372 prior sources and
a missing path. The 99 distinct Entries produced byte-identical launchers
for both the original and formatted inputs. All 396 cross-scans passed.
The S9 CLI driver checks 124 budget rows because it excludes the 12
Entries in `test/s7/providers.lang` and revisits five in `test/s5/entry.lang`
and 32 in `test/s8/turns.lang`.

The syntax walk now covers 367 passing files, 13 refusals, 112 comment
spans, 426 vectors and 7472 assertions. The eight new Parley sources
add 64 read and round-trip checks and 25 comment comparisons. The 19
files and two directories under the two new source folders add 46
directory walk checks. The original S9 totals below refer to the S9
tree. The separate offline token comparison was byte-identical.

## S9 on AArch64 Darwin

Run `make check-agents` for the [format and check commands](TOOLS.md).
It is part of the full gate. The two C drivers ran the following checks
with TinyCC, Node v23.10.0 and Deno 2.9.8.

- [fmttool](../test/fmttool.c) round-tripped 359 files in `domain`,
  `examples` and `test`. It matched 13 lexer or parser refusals and
  checked 87 comment spans. The 426 additional vectors include a 20 by
  20 context matrix and a fixed point at 1 MiB. It compared parsed
  declarations before and after formatting, then compared the bytes
  after a second pass. Total of 7337 assertions.
- [agenttool](../test/agenttool.c) ran 1917 commands with 276 expected
  JSON refusals and 25458 assertions. Cases include partial counts, file
  and output errors, long names, help, proof aliases, binder capture,
  implicit types, and the five dialog spellings as names and fields.
  Plain and JSON checks agree on the underlying failure.
- For 86 pairs of original and formatted admissions, the driver compared
  all eight format 1 tables in both directions. It counted source proofs
  by binding and separately accounted for generated cocell proofs. It
  checked 124 Entry rows against `bounds`, including the 64-prompt case.
- Eight launcher pairs matched byte for byte. The driver checked 17 mock
  runs per engine against source evaluation, output bytes, exit and
  reported bounds. Fourteen runs exercise the five [skill examples](../SKILL.md).
  The others exercise an S6 race and two S8 dialogs.

The token comparison in [TOKENS.md](TOKENS.md) uses a local rank file
outside the gate. It measures source text. The matched Python and Rust
excerpts are syntax checks only. The installed SDK and macOS fixtures
also run separately. No S9 check sent a live prompt.

## S8 on AArch64 Darwin

The gate adds the [dialog laws](../test/s8/dialog.lang),
[turns](../test/s8/turns.lang) and [refusals](../test/s8/expect.txt).
The [source oracle](../test/tasktool.c) ran 424 evaluations with
3580 assertions. Three guarded machines agree through fuel 64 on
success and on a last-turn fault. The checks include zero opens,
one-turn agreement with `ask`, early stops, a delayed Reply state,
overlapping sessions, host failure and cancellation. Two CLI
observations succeed. Four attempts to print private or residual
descriptions fail.

| Offline checks per engine | Node v23.10.0 | Deno 2.9.8 |
|---|---:|---:|
| [Dialog images](../test/s8/workflow.mjs) | 20 | 20 |
| Source results compared | 73 | 73 |
| Workflow assertions | 686 | 686 |
| [Provider fixture images](../test/s8/sessions.mjs) | 12 | 12 |
| Provider session assertions | 237 | 237 |
| [Pi serial pipe checks](../test/s8/transport.mjs) | 61 | 61 |
| Live provider prompts | 0 | 0 |

The fixtures split UTF-8 at byte boundaries and check that a new
lease cannot accept a previous terminal. They cover idle and busy
sessions, late opens, loss of history, changed requests, deadlines,
overflow and independent collectors. The byte scanner rejected all
4646 single-byte mutants and 4646 strict prefixes of `startLog` in
addition to the 6141 of each for S6.

[Storage](../test/dbtool.c) refused 32 new initial admissions and
round-tripped four programs. The S8 group ran 99 commands with 45
expected refusals and 2858 assertions. Switching the transition
branch gives the same bytes and keys as rebuilding the graph.
Updates that break a guard, law, observer scope, interference check
or workflow bound roll back.
The older group still passed 1070 commands with 424 expected refusals,
31179 assertions and the four independent key vectors.

The [MCP pipe test](../test/mcptool.c) received 208 replies with
1266 assertions. It checks all nine tools, independent requests,
malformed input, failed updates and equality with a CLI build.
[Protocol limits](../test/mcpbounds.c) exercised seven handler calls
with 7736 assertions. Each test uses disposable storage or memory.

The committed S7 controls below remain in the gate, including 84901
C assertions in the workflow harness. The extra S8 results above are
reported separately. The scalar and S6 engine comparisons still cover
2239 and 19541 source results respectively per engine.

Outside the gate the installed [Pi SDK test](../test/s7/pi-sdk.mjs)
intercepted two single-turn requests and both turns of a serial
session on each engine. The OS denied writes and network access.
The [local package peers](../test/s7/packages.mjs) and
[macOS preflight refusals](../test/s7/macos.mjs) also passed on
both engines. None received a live grant. Remote policy, latency,
billing and cancellation remain unmeasured.

## S7 on AArch64 Darwin

`make check-providers` is part of `make check`. It needs no provider
installation. See [the operator contract](PROVIDERS.md) and the
[fixture entries and laws](../test/s7/providers.lang). A second run
of the full gate under a macOS network denial also passed.

| Offline checks | Node v23.10.0 | Deno 2.9.8 |
|---|---:|---:|
| [SDK interface fixtures](../test/s7/adapters.mjs) | 511 | 511 |
| [Host, process and framing checks](../test/s7/host.mjs) | 188 | 188 |
| [Pi request and stream checks](../test/s7/pi-wire.mjs) | 87 | 87 |
| [Generated workflow checks](../test/s7/workflow.mjs) | 396 | 393 |
| Checked images per engine | 11 | 11 |
| Live provider prompts | 0 | 0 |

Deno checks the separate `/bin/ln` symlink setup command, while Node
checks the `runtime/runner.mjs` stdio-stream guard and direct Codex
relay child checks (`NODE_OPTIONS` refusal and `SIGTERM` exit while
awaiting stdin). Each provider
exercises all eight Fault arms and all five Reason codes through the
adapter and ABI. The suite covers split and incomplete UTF-8, zero
and absent usage, overflow, 16 MiB / 8192-line wire limits and empty
chunk caps, `DOMException` abort/timeout mapping, retry attempts,
aborted calls, failed and late opens, failed-cleanup force stops,
malformed replies, stale callbacks, process exit, teardown deadlines
and a stalled iterator. It verifies that a failed close prevents a
later conflicting turn. It checks package drift before import and
refuses interference in
[both](../test/s7/write-join.lang) and [first](../test/s7/write-race.lang).

The optional checks below ran separately on both pinned engines with
a clean environment. Use trusted local packages and a disposable
directory. Keep network access denied during package tests. Use
manual node_modules resolution on Deno and an external DENO_DIR. Run
`packages.mjs` and `pi-sdk.mjs` with `PI_OFFLINE=1` and both `HOME` and
the current working directory set to the empty working directory; run
`macos.mjs` from the repository root.

- [packages.mjs](../test/s7/packages.mjs) takes the installation,
  an empty working directory and the absolute path of
  [sdk-peer.mjs](../test/s7/sdk-peer.mjs). ACP 2.15.0 exchanged
  byte-split frames with a local peer. Cancellation targeted the
  exact request and session before close without queuing a racing
  `end_turn` reply. Codex 0.177.4 launched the stand-in with the
  expected ReadOnly and WorkspaceWrite arguments and the matching
  prompts on stdin. Pi 1.10.0 refused an unconfigured model
  (`Unavailable` without credentials) and constructed a tool-free
  in-memory session with a catalog fixture. Zero unrouted `fetch` calls
  occurred and both homes stayed empty.
- [pi-sdk.mjs](../test/s7/pi-sdk.mjs) takes the installation and
  empty working directory. With writes and network denied, the
  real Pi session consumed an injected local Responses stream and
  an HTTP 429. Each engine recorded two intercepted requests, no
  bypass and no retry. No production key was present.
- [macos.mjs](../test/s7/macos.mjs) takes `check`, a disposable
  parent directory and the installation. It requires the pinned
  native CLI and exercises the installed OS profiles. Outside
  writes, write symlink traversal, workspace `chmod` and `rmdir`,
  helper execution and re-launch of the allowed binary failed (read
  access outside the workspace is not restricted or tested by the
  `(allow default)` profiles). An inside write succeeded only with
  WorkspaceWrite. The no-key relay probe checked the Node pin,
  executable identity, CLI version and effective feature controls.
  Altered arguments, descriptor, cap and deadline were refused.
  ACP returned Denied. Codex and Pi returned Unavailable without
  credentials. All three refused before a workflow grant. With
  network and writes denied, the generated Pi preflight child
  rejected an unknown model and accepted the built-in catalog
  entry on both engines. It used an inert fixture value and empty
  stdin for these two checks. No prompt was sent.

S7 adds two executable mutation sites and owner/mode (`0700`) refusal
checks to the S6 controls for the fixed interpreter and the two
constants. The C harness now checks 84901 assertions (+39). ABI 1,
storage format 1, the four key vectors and
the S6 differential counts below are unchanged. No live provider
output, remote cancellation, uptime, latency or billing was tested.

## S6 on AArch64 Darwin

`make check` builds `build/flowscan` and `build/s6tool` alongside all S1
through S5 probes, scalar safety, storage and source-oracle checks, and
checks every C source with Clang `-std=c99 -Wall -Wextra -Wswitch-enum
-Werror`. See [WORKFLOW](WORKFLOW.md) for ABI 1, preflight, supervision
and remaining limits.

| Check | Observed |
|---|---:|
| Examples and focused scalar programs | 13 + 61 |
| Refusal fixtures in scalar gate (parse, check, S2, S4, S5, runtime IR) | 9 + 19 + 71 + 49 + 71 + 2 |
| Evaluation vectors and invalid scalar host requests | 86 / 17 |
| Proof, layout and module controls | 116 |
| Scalar modules validated and disassembled | 77 |
| Source and IR comparisons / scalar Wasm comparisons (Node + Deno) | 2239 / 4478 |
| Mock CLI results, exact bounds, host and observer refusals | 25 / 28 / 5 / 3 |
| Tasktool grid worlds, completed runs and assertions | 1296 / 9124 / 64140 |
| Storage commands, expected refusals and assertions | 1070 / 424 / 31179 |
| Storage initial refusals (S2, S4, S5, S6) | 101 + 49 + 71 + 3 |
| Storage round trips (S2, S4, S5, S6) | 68 + 8 + 5 + 3 |
| Workflow byte-scan single-byte mutants and truncations refused | 6141 + 6141 |
| Workflow executables built, scanned, validated and disassembled | 47 |
| Workflow grid worlds and oracle results compared per engine | 1296 / 19541 |
| Workflow JS assertions and paired path observations per engine (Node + Deno) | 303901 / 10380 |
| Workflow C harness assertions in s6tool | 84862 |
| Mismatches, unexpected traps and failures across all suites | 0 |

- [workflows.lang](../test/s6/workflows.lang),
  [boundaries.lang](../test/s6/boundaries.lang) and
  [solo.lang](../test/s6/solo.lang) discharge compound and Task path laws
  across all nine Task constructors (including `firstAssoc` on pure and
  scheduled races, duplicate requests, stream observers and missing vs
  measured-zero usage counts). [time.lang](../test/s6/time.lang),
  [memory.lang](../test/s6/memory.lang) and
  [demand.lang](../test/s6/demand.lang) pin `WASM_DEADLINE`,
  `WASM_RESERVE` and `REFUSE_RESIDUAL` on `check`, `build` and storage.
- [flowscan.c](../test/flowscan.c) tests the independent Wasm byte
  reader against claim tampering (`steps`, `stack`), induction-variable
  overwrite, invalid spans, a trailing byte and all 6141 single-byte
  mutations and 6141 truncations of the `lRace` module.
- [s6tool.c](../test/s6tool.c) verifies single-file `.mjs` publication
  (refusing `.wasm` workflow targets and leaving no sidecars), six
  executable mutations via `langc scan --bytes`, WABT `wasm-validate`
  and `wasm-objdump` (confirming only the four `parley.*` imports,
  `parley.workflow`, loop control and absence of `unreachable`,
  `call_indirect` and `memory.grow`), CLI exit codes 0 (`Success`), 1
  (`HandledFailure` on `lRace`), 2 (`NoJspi`, `MockWorld`, host file
  `Denied` and `InputLimit`) and 3 (`OutputFailure` on broken stdout
  pipes) on pinned Node and Deno, and 19541 oracle comparisons
  across 1296 grid worlds and focused edge cases.
- [workflow.mjs](../test/workflow.mjs) checks `NoJspi` with each JSPI
  API removed individually, manifest and capability preflight, exact
  `u32` and span validation, `validateRecord` mutations across Reply,
  Usage, Delta, Tool and Fault layouts, mutated descriptor rejection,
  offer-bound `start`/`read`/`cancel`, Wasm-initiated idempotent
  `cancel`, synchronous and suspended reentry, slot reuse generations,
  thrown/rejected adapters and imports, illegal promise and overflow
  returns, teardown that preserves the first error and stops all live
  slots, drained late failures, stalled-worker expiry supervision
  before and after grant ([s6-stall.mjs](../test/s6-stall.mjs)) and
  10380 paired path observations on both Node and Deno.
- [dbtool.c](../test/dbtool.c) preserves format 1 and all four
  independent key vectors, round-trips the three S6 positive files,
  refuses the three S6 negative files on admission, replays S6
  `WASM_RESERVE`, `WASM_DEADLINE`, `PATH_END` and `REFUSE_RESIDUAL`
  obligations on dependency updates with rollback, and checks `why` for
  all four S6 diagnostic codes.

## S5 on AArch64 Darwin

The [source runner](TASK.md) executes checked descriptions against a
local table of turns. The Wasm comparisons still cover scalar exports
only. The gate checks that the mixed file exports just `projected nat`.
It refuses to build each of the four Task and Entry files with no
scalar export and checks that no output file appeared.

| Check | Observed |
|---|---:|
| Examples and focused scalar programs | 13 + 61 |
| Refusal fixtures (parse, check, S2, S4, S5, runtime IR) | 9 + 19 + 71 + 49 + 71 + 2 |
| Evaluation vectors and invalid scalar host requests | 86 / 17 |
| Proof, layout and module controls | 116 |
| Program modules validated and disassembled | 77 |
| Source and IR comparisons | 2239 |
| Wasm comparisons across Node and Deno | 4478 |
| Mismatches and traps in accepted programs | 0 |
| Mock CLI results and exact P and W checks | 25 / 28 |
| Mock host refusals and forbidden output observations | 5 / 3 |
| Schedule grid worlds and total completed mock runs in tasktool | 1296 / 9124 |
| Assertions in tasktool | 64140 |
| Storage commands and expected refusals | 1041 / 417 |
| Storage assertions and failures | 30204 / 0 |
| Initial storage refusals (S2, S4, S5) | 101 + 49 + 71 |
| Storage round trips (S2, S4, S5) | 68 + 8 + 5 |

- [paths.lang](../test/s5/paths.lang) checks the nine Task interval
  constructors, congruence, restrictions to faces, derived map and
  partial application, and [bidir.lang](../test/s5/bidir.lang) checks
  bidirectional `first` and `map` on Task. The [manifest](../test/s5/expect.txt)
  pins diagnostics for false boundaries, branch inspection, open state
  and result types, polymorphic specialization and escape, unresolved Kan
  terms in scrutinees, values and watch handlers, nested tasks and
  closures, invalid continuations, missing or excessive bounds and
  interfering writes. Each refusal also runs through storage.
- [tasktool.c](../test/tasktool.c) computes expected race and join
  results for every combination of six ID orders, 27 time assignments
  and eight success or failure assignments. It checks all eight faults
  and all five reasons. It checks empty and full streams, UTF-8 text,
  snapshots, tool notices, overflow, a reserved terminal, late and
  duplicate records, cancelled callbacks, capped cleanup, iterative deep
  comparison on right- and left-recursive values, monotonic join
  completion sequence on offset-zero continuations, pre-dispatch refusal
  of non-concrete nested world payloads, null schedule pointers and
  unprintable `OP_TASK_CELL` values.
- Exact boundaries include 4096 accepted notices, 64 simultaneous
  deadlines, 64 arguments of 65536 bytes each and W of 4294967295 ms.
  The tests also cross each limit by one. The CLI checks equal bounds
  across equivalent expressions. W measures the virtual mock clock.
- [dbtool.c](../test/dbtool.c) and [dbfail.c](../test/dbfail.c)
  check the [independent Task key](STORAGE.md#independent-vectors),
  crafted invalid Task encodings, local self- and forward-reference
  cycles, malformed, missing and forged budget evidence blobs,
  unprintable `OP_TASK_CELL` signatures and exact budget bytes. They
  exercise direct and interval proofs, handler updates, state aliases,
  permission changes inside a fold, input checks erased from a type and
  bounds on dependents. Successful updates are compared with fresh
  admission. Failed updates preserve the previous graph.

## S4 on AArch64 Darwin

S4 extends both `build/gate` and `make check-db` with B1 through B5
and Event data tests, boundary checks, wire validation and storage
replay while keeping all S1 probes, S2 scalar controls and S3 storage
controls intact. See [checked data](DATA.md) for the rules and limits.

| Check | Observed |
|---|---:|
| Examples and focused positive programs (S2 + S4) | 13 + 60 (52 + 8) |
| Refusals (parse, check, S2, S4, runtime IR) | 9 + 19 + 71 + 49 + 2 |
| Fixed evaluation vectors (prior + S4) | 86 (51 + 35) |
| Invalid host requests refused | 17 |
| Proof, layout and module controls | 116 |
| Program modules validated and disassembled | 76 (68 + 8) |
| Source and IR comparisons | 2238 |
| Wasm comparisons with Node and Deno | 4476 |
| Mismatches and traps in accepted programs | 0 |
| Storage commands and expected refusals | 887 / 320 |
| Storage assertions and failures | 26593 / 0 |
| S4 refusals and round trips through storage | 49 / 8 |

- **B1 to B5 and Event data.** Eight positive programs under `test/s4`
  prove compound Path laws for UTF-8 text, limits and separate terminal
  reservation, prompt/reply/usage counts (missing vs measured zero and
  the S1 Codex sample), local cell decoding and DecodeFault values,
  Result pure/map/bind and composed pipelines, Antigravity/Codex/Pi
  with ReadOnly and WorkspaceWrite, all eight Fault arms with all five
  Reason codes, and Event Delta/Snapshot/Tool with closed Kind and
  Phase tags. Forty-nine refusal fixtures cover invalid syntax, UTF-8,
  unproved bounds, limit ranges, invalid models, restricted and
  in-block codecs, Result universe bounds, partial folds and residual
  non-scalar lowering.
- **Generated boundaries and ABI pinning.** `test/gate.c` tests 13
  malformed UTF-8 byte sequences at both the source lexer and raw
  decoder boundaries, exact 65536-byte literals, 65536 DEL-byte escaped
  printing for Text, Snapshot and Reply, 32768 + 32768 vs overflow
  append, 8192 vs 8193 decode bytes, 32 vs 33 JSON levels, 512 vs 513
  JSON nodes (plus exact-boundary syntax errors and surrogate-escape
  whitespace/newline invariance), `SIZE_MAX` and null input pointers,
  128 vs 129 model bytes, and codec signature limits (32 vs 33 fields,
  16 vs 17 levels, 256 vs 257 expanded work). Each S4 program's full
  `abi` output is pinned to its single closed Nat observation.
- **Storage, wire shapes and replay.** `test/dbtool.c` and
  `test/dbfail.c` check an independent 38-byte framed NUL text SHA-384
  vector, 19 crafted format 1 wire variants (`text_*`, `result_arity`,
  `agent_arity`, `limits_arity`, `fold_field`, `elim_arity`,
  `elim_zero`, `prog_ctor_arity`, `local_fam_arity`,
  `local_ann_arity`), replay of changed text, limits,
  model identifiers, append capacity, face-restricted `hcomp` system
  branches, erased data premises in types, decode target aliases,
  Result monad bindings, large `langc type` Text signatures, legacy
  colliding name precedence and all six S4 `why` help codes.

## S3 on AArch64 Darwin

`make check-db` runs inside `make check`. TinyCC builds the CLI,
`test/dbtool.c` and a separate fault driver from `test/dbfail.c`.
Clang checks each source. Only the fault driver defines
`PARLEY_DB_TEST`. Each run creates a private directory under `build`.
See [storage](STORAGE.md) for the format, trust boundary and pin.

| Storage check | Observed |
|---|---:|
| S2 refusals through initial admission, with no schema left | 101 |
| S2 modules checked, exported, reimported and compared | 68 |
| Storage command invocations | 711 |
| Expected refusals including the S2 cases | 239 |
| Assertions | 22053 |
| Failures | 0 |

Counts overlap. The original scalar gate below still runs separately.
No refused transaction may print a success result.

- **Identity.** Check two independent SHA-384 vectors, binder and
  display renames, constructor order, alias divergence and key reuse.
  Preserve distinct live family types even for equal content keys.
  Compare every column of all eight tables in both directions after
  snapshot copies. A forced collision on the second key must roll
  back the earlier insertion.
- **Updates.** The graph in `test/s3/graph.lang` changes with one
  check, zero dependent type checks and four rehashes. Compare live
  names, keys, Core and type bytes with independent builds. Replay a
  compound law, explicit path witnesses, arithmetic evidence, finite
  bounds and loop allocations. Check a broken endpoint and a failed
  memory bound. Require full repair on both declared and inferred
  type changes.
- **Queries.** Remove the batch source. Check direct, transitive and
  outgoing edges, signature conversion and cell and cocell types.
  Rename preserves caller keys and links. Refuse reserved or duplicate
  names, including a clash with a pending dependent. Check specific
  fix hints and on-demand explanations.
- **Recovery.** Check version and open failures, corrupt bytes, missing
  evidence, stale revisions, constraints and lock conflicts. Limit page
  count to force a full database, fail a VFS sync, interrupt a statement
  and exit a child after dirty pages reach disk. Compare the reopened
  graph to the old snapshot. A second reader sees all old keys while
  the writer sees all new keys. Interrupt import and export before
  publication and preserve existing destinations. At an injected
  five-slot limit, replace an existing binding and reject growth
  beyond the limit for bindings and constructors.

`make probe-db` is an optional measurement. It checks the writer's
hashes before timing [checked graphs](../probe/CAPABILITY.md#checked-definitions-and-updates).

## S2 on AArch64 Darwin

TinyCC builds the CLI and four C test programs. Clang checks the
sources. The S1 probes below still run. See [KERNEL](KERNEL.md)
for the rules, proof limits and source of the port.

| Check | Observed |
|---|---:|
| Examples and focused positive programs | 13 + 52 |
| Parse, check, focused and runtime representation refusals | 9 + 19 + 71 + 2 |
| Fixed evaluation vectors | 51 |
| Invalid host requests refused | 17 |
| Proof, layout and module controls | 116 |
| Program modules validated and disassembled | 68 |
| Branch tables, loops and memory accesses | 124, 57, 1285 |
| Unsigned divisions and remainders with a nonzero guard | 8 |
| Source and IR comparisons | 2230 |
| Wasm comparisons with Node and Deno | 4460 |
| Mismatches and traps in accepted programs | 0 |

`build/fronttool` checks synthetic domain-declaration and kernel regressions
(`test/fronttool.c`), while `build/langc` and `build/gate` check the embedded
`domain/domain.lang` (`build/domain.c`) before every program. `build/pathtool`
checks paths, conversion and normalization. `test/gate.c` runs each
negative program through the CLI and checks the expected diagnostic
and absence of a module. The refusal lists are in `test/parse`,
`test/check` and `test/s2`. The two runtime refusals are the branching
tree and closure in `test/ir`.

The gate validates program modules with `wasm-validate`, checks
headers and instructions with `wasm-objdump` and runs the same inputs
in both engines. The input grid includes the largest unsigned word.
The old unchecked addition in `test/s2/original.lang` must fail.
The new `addPrice 18446744073709551615 1` must return `none`.
A matching trap fails. A deliberately trapping control checks this
failure and detects a call before validation of the whole input batch.

`test/safetytool.c` pairs admitted IR with malformed variants and
changes bytes in otherwise accepted modules. It tests evidence,
divisors, indices, defaults, projections, allocation and stack bounds.
An extra boundary module runs at the word, operand and local limits.
The gate excludes these controls from the program comparison totals.
The tests check the implementation of the proof. The proof covers
inputs beyond those in the execution grid.

## S1 baseline

The S1 gate exited 0 on AArch64 Darwin on 2026-12-13. It used the kit from
`parley-lang` S0 commit `023e320782feb937a7f849515d99d83d17032f4d`
(seeded from `lang-template` `tcc-wasm` at `5265a2a`) and the offline
probes below.

| Check | Observed |
|---|---:|
| Examples | 10 checked, 0 failed |
| Parse refusals | 9 |
| Check refusals | 19 |
| Evaluations | 32 |
| IR lowerings | 10 |
| Valid Wasm modules | 13 |
| Differential cases | 813, 0 mismatches |

The old `test/gate.sh`, `test/review.sh` and `build/fronttool` passed.
Counts overlap. The kit counted a pair of traps as agreement. The
overflow example printed `trap` and exited 0 in both runs.

## Offline probes

- `make probe-jspi` compiles one WAT fixture. Both APIs were absent
  on default Node v23.10.0. With `--experimental-wasm-jspi` Node
  suspended and resumed with 42. Deno 2.9.8 did the same by default.
- `make probe-sqlite` verifies the archive digest. SQLite 3.54.1
  preserved 42 after commit and reopen. A second reader saw 42 while
  the writer saw 43. Invalid keys and a foreign key violation failed.
  Rollback and reopen restored one row. A bad open gave code 14.
- `make probe-hash` is an optional benchmark. Timings and SDK checks
  stay outside the gate. [CAPABILITY](../probe/CAPABILITY.md) lists
  commands, versions, results and remaining checks.
