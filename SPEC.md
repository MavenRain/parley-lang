# parley-lang specification

The [design](design/DESIGN.md) gives the
requirements. [PLAN section 1](docs/PLAN.md#1-rulings) records the
user's 16 answers and the pinned port source. The requirements below
describe the intended language. S7 adds [provider adapters](docs/PROVIDERS.md)
to S6's [one embedded Wasm and JSPI
executable](docs/WORKFLOW.md) on top of [Task paths and offline
execution](docs/TASK.md), [checked data](docs/DATA.md),
[checked storage](docs/STORAGE.md), the
[kernel and scalar target](docs/KERNEL.md) and S1 probes.
[CAPABILITY](probe/CAPABILITY.md) separates measurements
from documented features and open checks.

## 1. Purpose

A program describes a bounded asynchronous conversation with agents.
It can run independent reviews, collect evidence, race tasks and
continue a conversation. Every provider outcome has a type. The checker
must reject a program that can cause a runtime error (R1). This includes
the generated Wasm and the fixed JavaScript code that executes it.

The TinyCC host resolves and checks definitions, stores them in a
portable database and builds one `NAME.mjs` containing Wasm and a JSPI
launcher for Node and Deno. The core provides only the data and
operations needed by design sections 1 to 3 as ruled in S1. Section 4
of the design describes tools, adoption and funding outside the core.

## 2. Programs

Text is scratch input. The ordinary definition form is

```text
def NAME : TYPE := TERM
```

A declaration uses earlier names in the batch and checked names in
one database snapshot. Resolve all metavariables, including inferred
result types, before admission. A definition needs no fixed first
declaration. A selected executable entry must have the B8 `Entry` type
in section 5, carrying its static `InputLimits` and finite resource
contract. A batch of library definitions may have no entry.

Reject program `family` declarations, `axiom`,
`def rec`, direct or mutual recursion, forward references, duplicate or
reserved names, shadowing of core or domain names, unresolved names,
arity and type errors, unsupported universe levels and invalid literals.
The embedded sample domain is host input. It cannot be supplied by a
program. The checker admits `cell` and `cocell` declarations under R3.
Keep all other general data declarations, postulates, general
recursion, partial matches, arbitrary host calls, unsafe casts, free
session handles and unbounded entries out. No source form injects code
into the adapter. An unsupported lowering is a compile-time refusal.

### Checked definitions and changes

R6 to R8 and Q-S1-1, 10 and 11 govern `parley.db`. See
[format 1](docs/STORAGE.md#format-1) and [validation](docs/VALIDATION.md).
The checker accepts `def NAME := TERM` when the body synthesizes a type.

- Store parley-lang definitions only. No TypeScript syntax, declarations,
  emitted type files or SDK objects. The fixed JS boundary may use
  published JS interfaces. Keep a checked Core term, its fully resolved
  type, all target keys and checked obligations. A definition is
  immutable at a key. A namespace maps names to keys. Reverse edges
  support impact queries. Keep versioned formats independent of native
  layout, pointer size and database row order.
- S1 selects a 48-byte SHA-384 key under the benchmark and assumptions
  in [CAPABILITY](probe/CAPABILITY.md#definition-hash). Hash a versioned,
  domain-separated canonical syntax tree including resolved types.
  Encode constructors unambiguously, length-prefix variable fields,
  normalize bound names by position and substitute target keys for
  external references. Exclude display names, locations and formatting.
  A reference cycle without an admitted internal binder is refused.
  Identical canonical bytes may reuse an existing key. A key hit with
  unequal bytes is a collision and aborts the transaction.
- `langc add FILE` parses and checks the submitted batch once against
  a stable snapshot. Build the proposed graph privately, starting at
  the changed definitions. Walk affected live dependents in dependency
  order. Keep old immutable nodes. Commit definitions, types, edges,
  laws and name changes together only after every check succeeds.
- For the same resolved type, substitute the new key and rehash affected
  dependents without rerunning their type check. Replay affected tests,
  contracts and proofs, including recorded conversion and resource
  obligations that depended on an unfolded value. For example, replacing
  `n : Nat := 1` by 2 preserves its type but invalidates a proof that
  `n` is 1. Refuse the commit. A cache keyed only by the old result type
  is insufficient. Require evidence that the remaining derivations
  still apply. O3 defines the acceptance test for this optimization.
- For a type change, including a shift in an inferred result, require
  updated and checked definitions for the entire affected dependent
  closure in the same transaction. Rerun affected tests, contracts and
  proofs. A partial repair cannot commit. A stale snapshot or failed
  write must not apply a partial change. A reader sees the complete
  old or new graph.
- `rename OLD NEW` changes one name mapping. Work is independent of
  caller count. No definition or caller key changes. `callers`,
  `dependents`, `type` and `find` read direct 1-hop callers, transitive
  reverse dependents, types and matching signatures from the database
  (with `refs` for direct outgoing references if retained from the
  Q-S1-11 port). They do not reread text. Distinguish direct
  relationships from transitive impact.
- Return a structured refusal with a stable code, the exact affected
  definition or storage operation, any failing law, contract or type
  constraint and a fix hint. `why CODE` supplies detail on demand.
  Report busy, open, full, corrupt, I/O, constraint, conflict and
  collision failures explicitly. Roll back the pending work. Enable
  foreign keys per writer. Serialize SQLite use in this host. Export
  only a consistent, closed single-file snapshot.

## 3. Type formers

Use [F1 to F15](formers/FORMERS.md) and the
[TinyCC Wasm realization](formers/tcc-wasm.md). R3 restricts new
type constructors and higher kinds to computational cell monads and
their duals. Represent finite enumerations, records and variants by
checked cells over sums and products. The port must check formation,
positivity, indices, paths and guarded productivity. A constructor cannot
embed arbitrary negative recursion. A continuation in a task operation
has a fixed response domain and a checked, total task as codomain.
Unsupported formation gives `REFUSE_CELL`.

| Former | S2 evidence | Limit |
|---|---|---|
| F5 to F8 | Sample carriers, structural folds, finite walks and bounded List unfold. Closed branching trees can normalize. | The target refuses runtime trees and loops without a finite proof. S5 adds Task at source level. |
| F9 and F10 | Functions and dependent motives compute in the checker. Direct continuations can specialize. | The scalar target refuses runtime closures. The source runner requires bounded Task continuations. |
| F11 to F13 | Sigma projections and eta, computational paths, transport, composition and Glue. | Check endpoints and overlaps before erasure. Refuse residual higher operations. |
| F14 | Type 0 and Type 1 without cumulativity. | No higher source level. |
| F15 | Indexed cells, labelled cocells, finite arithmetic and indexed evidence. | Check parameter uniformity and index conversion. Retain live data and safety conditions. |

F1 to F4 keep their sample operations. The S2 safety proof applies to
each admitted scalar entry. Library terms may have no scalar ABI.

## 4. Structures

- **Monad, F5.** Keep pure, map and bind on Option, `Sum E` and List.
  Use the carrier `Result A E` with cases `Ok A` and `Err E`. Map
  and bind the success side. S5 adds Task with `done`, derived map,
  `then` and the paths in section 6.
- **Algebra, F6 and F7.** Fold Nat, List and admitted finite cells.
  The Task eliminator must preserve paths. Use guarded steps for the
  new TurnStream and Dialog duals. Observations have finite limits.
  A bounded unfold into List remains available. No unrestricted
  infinite value is materialized.
- **Filter, F8.** Keep filter on Option and List. Filtering a prompt
  result never erases an already issued prompt from the budget.

## 5. Core types

This is type notation for the contract, pending the canonical printer.
All new data use cells or their duals. Closed records abbreviate
products. A newtype is a checked one-field cell. Counts and byte
lengths are Nat with representability proofs. Q-S1-3 to 8 and 12
determine the shape. Probe-forced details below address provider gaps.

| Group | Representation and meaning |
|---|---|
| B1 | `Text` is checked UTF-8 and its byte length. No unchecked byte-to-text cast. |
| B2 | `Millis` and `Bytes` wrap Nat. `NonZero` carries a witness. `Limits` includes a positive turn deadline, final reply byte cap, per-event byte cap, event count cap and cleanup allowance. The terminal slot is reserved separately. |
| B3 | `Prompt` wraps Text. `Reply` is final Text paired with `Usage`. `Usage` is a closed record of optional Nat input, output, cached-read, cache-write and reasoning counts. Probe-forced absence differs from a measured zero. Keep provider totals intact. |
| B4 | `Agent` has Antigravity, Codex and Pi arms. Each holds a model name and `ReadOnly` or `WorkspaceWrite`. No raw flags, credentials, URLs or tool grants in the value. |
| B5 | `Fault` is shared by all providers. `DecodeFault` classifies invalid text, syntax, shape and size. Invalid arguments and storage errors have separate closed host results. |
| B6 | `Task A` describes scoped work. `Event` is `Delta Text`, `Snapshot Text` or `Tool (Kind, Phase)`. Closed tool and phase tags include an unknown category. `TurnStream` is the guarded stream cocell in section 6, observed one-pass inside `watch`. |
| B7 | `Dialog` is a guarded cocell introduced by `dialog` and observed by `step` from a successful Reply to stop or a next Prompt and Dialog. The runner keeps the session. |
| B8 | `InputLimits` caps argument count and per-argument bytes. `Exit` is output Text paired with a closed status such as success or handled failure. `Entry` is a checked cell pairing `InputLimits` with `List Text -> Task Exit` so static input bounds live in `parley.db` for check-time P/W derivation, rechecks and manifest emission. Startup refusals and interrupts belong to the launcher. |

**Proposed closed Fault cases, grounded in the probes.** Use `Refused`
for an explicit content refusal, `Denied` for policy or authorization,
`Unavailable` for missing provider or model, `Limited` for a rate or
provider request limit, `Over` for exceeded capacity or truncated output,
`TimedOut` for an elapsed deadline and `Cancelled` for another stop.
`Broken Reason` uses a closed reason such as transport, malformed reply,
lost session, process exit or unknown provider fault. Catch adapter
throws and rejections. Never expose credentials, stderr, arbitrary
exception objects or tool payloads in this sum. A failed tool notice
alone need not terminate a turn. Provider-documented end status decides.
See [B3 to B7 evidence](probe/CAPABILITY.md#consequences-for-b3-to-b7).

## 6. Core operations

The following signatures use type parameters implicitly. `(A,B)` is a
product. S4 implements the seven B1 to B5 data operations from `append`
through `decode C` in the parser, checker, evaluator and store. See
[DATA](docs/DATA.md). S5 implements `done` through `ask` and `entry`
with an [offline mock](docs/TASK.md). S8 implements B7 and the scoped
[dialog observer](docs/DIALOG.md).

```text
append    : Text -> Text -> Text
length    : Text -> Bytes
compare   : Text -> Text -> Ordering
prompt    : Text -> Prompt
text      : Reply -> Text
usage     : Reply -> Usage
decode C  : Text -> Result C DecodeFault

done      : A -> Task A
then      : Task A -> (A -> Task B) -> Task B
both      : Task A -> Task B -> Task (A,B)
first     : Task A -> Task A -> Task A
watch     : Agent -> Prompt -> Limits -> S -> (S -> Event -> S) -> (S -> Result Reply Fault -> A) -> Task A
ask       : Agent -> Prompt -> Limits -> Task (Result Reply Fault)
dialog    : (S -> Reply -> Option (Prompt, S)) -> S -> Dialog
step      : Dialog -> Reply -> Option (Prompt, Dialog)
converse  : Agent -> Prompt -> Limits -> Nat -> Dialog -> Task (Result (List Reply) Fault)
watchDialog : Agent -> Prompt -> Limits -> Nat -> Dialog -> S -> (S -> Event -> S) -> (S -> Result Reply Fault -> A) -> Task (Result (List Reply) Fault, List A)
entry     : InputLimits -> (List Text -> Task Exit) -> Entry
```

B1 to B5 also have literals, validated constructors, projections and
exhaustive matches. In `watch`, `dialog` and `watchDialog`, state `S` and output `A`
must be checked closed data (excluding `TurnStream`, `Dialog`, `Task`
and closures). `Ordering` has less, equal and greater cases. Use
total bytewise comparison and bounded concatenation. The checker must
establish capacity before a pure operation. `decode C` requires a checked,
finite cell codec for C and validates the complete payload. Decode
failure is a value. Q-S1-5 gives no provider schema. No general file,
HTTP, process, clock, environment, credential or session operation is
part of the base.

### Task and its paths

Check the [nine interval constructors](docs/TASK.md#nine-interval-cells)
with `build/langc check test/s5/paths.lang`. The S5 mock interprets
closed Task points and entries. Source `first` also projects the first
field of a product. The scalar target has no Task or TurnStream ABI.

`done` returns a value. `then` feeds the first value to a total
continuation. `both` starts the ready work on both sides and joins both
outcomes in input order. A fault in a Result is still a value.
`first` starts competing work and returns the first terminal value of
the common type. An early failure can win. There is no branch index.
Retry-until-success needs an explicit bounded policy.

Q-S1-4 requires path cells in Task. In these equations `=` denotes an
inhabitant of `Path (Task T) left right` at the common result type.
`map f x` abbreviates `then x (fun a => done (f a))`. `assoc` changes
`((a,b),c)` to `(a,(b,c))`. `swap` exchanges fields and `fst` and
`snd` project the two fields.

```text
then (done a) f                       = f a
then x done                           = x
then (then x f) g                     = then x (fun a => then (f a) g)
map swap (both x y)                   = both y x
map assoc (both (both x y) z)         = both x (both y z)
map snd (both (done ()) x)            = x
map fst (both x (done ()))            = x
first x y                             = first y x
first (first x y) z                   = first x (first y z)
```

Every eliminator must give well-typed action on these paths. Use
congruence under continuations. Reject an observer that reports which
side of `both` completed first. Include the evaluator, code generation
semantics and resource observations in the obligations. Do not infer
idempotence. Two equal-looking prompts are two occurrences and both
count. Derive list traversal from folds, a nonempty race from `first`,
retry from fuel, and panels from traversal and `then`.

For a fixed mock world, assign replies, event order within each turn
and a strict order of terminal completions to logical occurrences.
Preserve assignments when transporting a schedule along a path.
Ties need one total order independent of left or right position and
pair grouping. The least completion wins a race. Do not run a fresh
tie break at each internal node. Preserve the completion stamp through
reassociation. Cleanup cannot move it. A program sees the result,
never the stamp. Test all ties, failures and delayed cancellation on
bounded grids. A schedule or adapter that distinguishes reassociation
needs repair before admission.

Treat external effects conservatively. Isolate concurrent work on
independent snapshots or reject it when conflicting reads, writes,
shared sessions or ordering effects can distinguish the paths. A race
cannot undo an external action. Reject a write race without isolation
and a proven disposition for loser writes. Do not obtain the paths by
hiding program-visible differences. See O4 and O6.

### Turns and dialogs

Under Q-S1-7 and 8, `TurnStream` is the guarded stream cocell whose
semantic observation step is
`next : TurnStream -> Sum (Event, TurnStream) (Result Reply Fault)`.
The left arm supplies an event and a smaller remaining stream. The right
arm supplies the single terminal success or failure. No event follows
a terminal. A turn may have zero events. Programs do not receive raw
`TurnStream` values directly; instead, `watch a p lim init onEvent onEnd`
runs a total, runner-driven one-pass coalgebraic fold over the stream.
The runner owns the source, advances each position at most once within
the remaining byte and event budgets, updates checked closed state `S`
with `onEvent` on each event, and finishes with `onEnd` on the single
terminal `Result Reply Fault`, returning checked closed data `A`. Because
`TurnStream` never escapes `watch`, a program cannot skip the terminal
sum, leak a stream or `Task`, or re-observe a consumed slot, and `read`
can release each observed slot immediately on one stack.

An observer cannot block the runner, spawn effects or read the global
arrival order. A delta appends, a snapshot replaces provisional text,
and a tool notice reports only bounded classification metadata. Never
assume that provisional text equals the final text. `ask a p lim` is
defined as `watch a p lim unit (fun _ _ => unit) (fun _ r => r)` and has
the same limits. Preserve the same stream view in dialog turns through
a scoped observation of each turn. The plain `converse` view discards
the event summaries. For O5, `watchDialog a p lim n d init onEvent onEnd`
returns the same result paired with a list of summaries. Each turn
folds from `init` and contributes exactly one `onEnd` value, in order,
including an observed fault. Zero fuel gives `(Ok [], [])`. The observer
has no access to the dialog state or the next turn's stream.

`dialog f s` introduces a guarded `Dialog` over checked closed state `S`,
with step law `step (dialog f s) r = map (fun (p, s') => (p, dialog f s')) (f s r)`.
`converse agent p limits n d` runs at most n prompts on one private
session. Zero fuel gives `Ok []` without opening a session. With positive
fuel send p. A fault stops with `Err fault`. A success adds the reply in
turn order and consumes one unit of fuel. With no fuel left finish.
Otherwise `step d reply` stops or supplies the next prompt and state.
There is no speculation. Close on stop, exhaustion, refusal, timeout,
cancellation and host failure. No other task can share the session.
The following equations are observational laws, each subject to the
same supplied replies, event schedules and limits.

- Folding no events returns `onEnd init terminal`. Folding an event `e`
  then a tail equals folding the tail from `onEvent init e`. Projecting
  `watch` with unit state and identity terminal handler equals `ask`.
- Zero fuel is a unit for the empty conversation. One turn has the
  result of the corresponding single fresh ask mapped to a singleton
  list on success. A stopping step adds no turn. When fuel remains after
  turn 1 returns `Ok r1` and `step d r1 = some (p2, d2)`, the result
  equals the tail dialog at one less fuel on the same session with `r1`
  prepended on `Ok` and any tail `Err` propagated unchanged.
- Bisimilar guarded states with equal next observations on all replies
  agree at every finite fuel. A fault or cancellation has no successor.
  Distinct sessions cannot exchange events, late results or history.

### Static resources and failure containment

Q-S1-14 requires a finite prompt bound P and wall time bound W in ms
for every entry. Reject missing input maxima, unknown loop sizes, any
unbounded continuation, unrepresentable arithmetic and unbounded host
work. Bind argument count and byte lengths before evaluation. Count
each issued prompt, retry and fallback, including a losing branch.
Disallow hidden retries or extra model work outside the accounting
contract. An SDK-internal tool iteration, token count or bill is a
separate quantity. A prompt bound alone cannot bound charges.

S5 derives [P and virtual W](docs/TASK.md#static-bounds) with
`langc bounds FILE NAME` and checks them on every affected storage
update. A mock tick has a defined virtual cost. A guarantee about a
physical host still needs the remaining O7 checks below.

A conservative analysis may use the following rules. W includes a
verified local execution allowance. Charge startup and final teardown
once per entry. Add local work by bounded cost on a common normalized
representation. Account for per-event processing up to the caps.

| Form | P | Additional wall allowance |
|---|---:|---|
| Pure computation | 0 | Its checked local cost |
| ask or watch | 1 | Setup, deadline, observer work, cancellation and cleanup grace |
| then | Sum with maximum over continuation inputs | Sum with maximum continuation allowance |
| both or first | Sum of both budgets | Sum of allowances is safe even with serialization. Include settlement of a loser. |
| Match | Maximum of alternatives after the discriminant | Maximum of arm costs after the discriminant |
| Bounded repetition, retry or dialog | Sum over the fuel bound | Sum over the fuel bound plus bounded session management |

Use path-invariant charges for administrative steps and an associative
join of resource bounds. For example, reassociating a race cannot
reserve additional prompts. Recheck budgets after changes to dependency
keys. Report P and W in `langc check --json` with parsed, typed and
laws_discharged counts and actionable refusals. The launcher validates
the manifest and prints the same bounds before the first prompt. Enforce
an absolute deadline and per-turn deadlines. Timers require a responsive
supervisor and bounded local work. Without a supported host envelope
a hard wall bound remains unproved. O7 requires refusal in that case.

Compute separate upper bounds for simultaneous slots, input and result
storage, event queues, continuation environments, stack and peak memory.
Sum branch footprints that can overlap, including a cancelling loser.
Enforce quotas before allocating or copying. Reject an impossible
reservation before prompting. Never truncate a terminal or silently
drop a required event. Use backpressure or terminate the turn with
`Over`. A host kill, power failure or loss of scheduling lies outside
the program guarantee in E-11.

## 7. Target and instance encoding

R5 and T3 require one `NAME.mjs` per executable. It embeds one validated
Wasm module, the entry and resource manifest and fixed JavaScript code.
No separate module or user-authored JS is needed. Host engines, provider
packages, native CLIs and authorization are environmental prerequisites.
List and version them. A single file cannot grant access to a provider.
Do not embed secrets or workspace contents.

### Proposed ABI and checks

| Type | Encoding at the boundary |
|---|---|
| Nat, lengths, durations and counts | Range-checked unsigned integers. Use exact arithmetic for validation. Reject overflow, unsafe JS conversions and invalid lengths. |
| Text, Prompt | Validated UTF-8 in a bounded region with offset and byte count. Validate both before any read or write. |
| Products, sums and lists | Ordered fields, checked variant tags, counted bounded sequences and explicit presence bits. No raw object or exception crosses the boundary. |
| Usage, Event, Fault, terminal result | Versioned tags and bounded fields from section 5. Keep missing counts distinct. Keep tool payloads and internal reasoning private. |
| Slots | Private table index and generation with finite reuse bound, scoped to a turn or session. No program constructor. |
| Types, paths, proofs | Erase only checked evidence with no computational payload. Retain required computation of transport, indices and any safety conditions until justified. |
| Entry | Bounded argument vector and a distinct output and status record. Diagnostics and the preflight budget must not corrupt output text. |

The compiler emits first-order code with statically bounded stack,
validated address ranges and a fixed memory minimum equal to its maximum.
Prove safe indexing, conversion, addition, multiplication and division
before emission. Use folds as loops. Scan instructions and function types
after emission. Refuse unchecked tables, forbidden opcodes, unproved
traps or unexpected imports and exports. Wasm validation alone cannot
establish R1. An unused arm of a conditional must not force a failing
computation. Check the effect of erasing a proof on its demanded values.
S2 tracks demand through lowering. The verifier must discharge every
reachable demand at the entry boundary. The [gate](docs/VALIDATION.md)
includes projection, invalid Flag and allocation tests. The fixed test
host must reject invalid input before calling any export.

Before any prompt, check both JSPI functions, input and output bounds,
resource reservations, requested permissions and provider availability.
Emit `NoJspi` before SDK initialization if either function is missing.
Wrap entry exports with `WebAssembly.promising`. Use the following four
private imports. S6 defines their byte layouts, tags and ABI 1 framing
in [WORKFLOW](docs/WORKFLOW.md#abi-1).

| Import | Contract |
|---|---|
| `start` | Validate a bounded turn descriptor, allocate a fresh slot and return immediately. Open or reuse only the runner's allowed session. Return an explicit failure on preflight errors. |
| `wait` | The only `WebAssembly.Suspending` import. Await one ready slot, event, deadline or terminal. Resume with a tagged record. Never enter Wasm recursively. |
| `read` | Copy validated data only within the advertised span. Refuse malformed or oversized data. Release or acknowledge the observed slot state. |
| `cancel` | Request bounded shutdown of a turn or scope, including session close. Repeated cancellation is harmless. |

The Wasm loop starts ready work before waiting. Install rejection
handlers before publishing a slot. On a race, preserve the winner,
stop the loser and bound shutdown before returning. Invalidate a slot
before reuse, drain late failures and isolate or terminate stuck local
work. Preserve the first terminal cause across timeout and completion
races. A cancel acknowledgment alone does not establish remote rollback.

The fixed adapter translates only the three selected provider interfaces.
ReadOnly forbids agent writes. WorkspaceWrite limits writes to the
approved workspace. Both modes require effective enforcement for every
tool, including subprocesses, inherited configuration and extensions.
When the adapter cannot enforce the chosen mode, return `Denied` before
sending. Do not silently downgrade, request wider rights or expose an
unrestricted mode. Model and prompt strings are data. They cannot
change the launcher, permission mode or host command options.

## 8. Host and target

[PIN](PIN) fixes the TinyCC host. Port the kernel and R1 checker from
errand-lang `6e2f63ef95ab55cdcb1518089db327af6e8160a0` first. Use the same
source for the database, fmt, JSON check and MCP surfaces. Extend the
kit's Wasm writer. Apply this project's specification to every port.

- **Probe-forced.** Node v23.10.0 reported neither API by default and
  resumed at 42 with `--experimental-wasm-jspi`. Deno 2.9.8 resumed at
  42 without an engine flag. Only a local promise was exercised.
- **Probe-forced.** TinyCC and SQLite 3.54.1 passed a disposable
  transaction, reopen, separate-reader check, rollback and failed open.
  S3 uses the same SQLite build for `langc add` and graph queries.
- **Probe-forced.** ACP negotiated a session. Codex completed one
  read-only turn. Pi constructed an isolated session. The ACP and Pi
  live checks remain blocked. The S1 prompt allowance has ended.
- **Probe-forced.** The S1 kit accepted an addition that trapped in
  both eval and Wasm. S2 rejects unchecked addition and the sample
  returns `none` when the sum does not fit. For each
  E-1 to E-11 obligation in [PLAN](docs/PLAN.md), require a refusal or
  a typed outcome, plus negative cases. Cross-check the evaluator and
  the emitted module on identical bounded schedules before live use.

## 9. Open items

### RULED 2026-12-13 (USER)

All decisions below are recorded individually in
[PLAN section 1](docs/PLAN.md#1-rulings). No unanswered S1 question
remains. The implementation choices below still need verification.

| IDs | Decision |
|---|---|
| Q-S1-1, 2, 3 | Only parley-lang definitions. Keep the proposed order and all three providers. |
| Q-S1-4, 5, 6 | Task paths, final text with closed usage and local typed decode, one shared Fault sum. |
| Q-S1-7, 8, 9 | Runner-owned Dialog sessions, a stream cocell and a single embedded executable for Node and Deno. |
| Q-S1-10, 11 | Choose the fastest non-lattice-based post-quantum hash. Port the named components and extend the kit's Wasm writer. |
| Q-S1-12, 13, 14 | Two restricted modes. One S1 attempt allowed per provider. Publish static prompt and time bounds before dispatch. |
| Q-S1-15, 16 | User installs S10 drafts. Keep account-wide funding and placeholders pending user values. Wait for approval before listing. |

### Verification by slice

| ID | Issue | What closes it |
|---|---|---|
| O1 | Kernel and host safety, including F6, F9, F10, F14 and F15 limits | S2 checks the [scalar subset](docs/KERNEL.md) and S6 verifies the [workflow target](docs/WORKFLOW.md) with register checks, fixed memory, unsigned guards, byte-level scanner controls and WABT disassembly. Recheck these obligations for each extension. |
| O2 | Key format, speed and security assumptions | Closed for [format 1](docs/STORAGE.md#format-1). SHA-384 led the [checked workload](probe/CAPABILITY.md#checked-definitions-and-updates). Four [independent vectors](docs/STORAGE.md#independent-vectors) and an unequal-byte collision test guard all 48 bytes. Revisit for a changed workload or security target. |
| O3 | Reusing type checks in a dependent graph | Closed for the [S3 rules](docs/STORAGE.md#updates) and extended in S4, S5, S6 and S8. The gate compares incremental and fresh builds, checks zero dependent type checks, invalid proofs, scalar, Task and S6 workflow bounds, residual demands, inferred shifts, partial and complete repairs, stale reads, rollback and export with reimport. Extend replay for every new typing rule. |
| O4 | Task paths with effects, tie order and resource accounting | S5 checks nine paths, tie grids, cancellation, regrouping and write refusals in the [source runner](docs/TASK.md). S6 compares both pinned mock executables against S5 across all nine paths, 1296 grid worlds and focused cases. S7 refuses conflicting work without confirmed settlement. S8 checks serial and concurrent dialogs under the same bounds. |
| O5 | Event representation, stream scope, decode and ABI | S4 fixes [checked data and codecs](docs/DATA.md). S5 handles stream order, snapshots, overflow, terminal errors and late records. S6 fixes [ABI 1](docs/WORKFLOW.md#abi-1) layouts, validation, missing vs measured-zero counts and tags. S7 checks split UTF-8 and provider records. S8 scopes a fresh fold to each turn through `watchDialog`. |
| O6 | SDK capabilities and confinement | [S7](docs/PROVIDERS.md) checks pinned packages, mode enforcement, buffering, retry control, loss of session and cancellation on both engines. ACP still lacks policy proof. Pi requires a configured model and refuses WorkspaceWrite. S8 checks serial reuse only for tool-free ReadOnly Pi. Require fresh approval and a cap for any live test. |
| O7 | Bounds on actual hosts | S5 checks InputLimits, Entry and mock budgets. S6 establishes the [execution envelope](docs/WORKFLOW.md#resource-limits-and-o7) with capacity and JSPI checks, separate P and W reporting and supervised expiry on both engines. S7 checks adapter reservations, unaccounted work, child deadlines and bounded close. S8 bounds dialog steps and history. S9 verifies [JSON Entry bounds](docs/TOOLS.md) against `bounds` and both launchers. |
| O8 | Survey gaps and minimality | S10 checks the four [bounded mock ports](docs/PORTS.md) and missing input cases. Folds, finite tags and existing Tasks suffice for these schedules. The 96-call round needs a split. Open decoders and global timing across groups remain outside the result. Require a minimal counterexample before proposing a primitive. |
| O9 | Adoption and funding | The two [S10 drafts](docs/RULES.md) await the user. S11 supplies [discovery drafts](llms.txt) and an [offline x402 fixture](docs/SERVICE.md). [S12](docs/MEASUREMENT.md) reproduces counts from bounded evidence. External usage, payments and adoption remain unknown. Keep account-wide funding. The user chooses prices, payee, facilitator, channels and any AgentFund milestone. Listing requires separate approval. No publication or payment setup. |

## 10. Milestones

The slice order in [PLAN section 9](docs/PLAN.md#9-slices) governs.
These kit milestone names group related obligations. They do not reorder
the work.

| Milestone | Scope |
|---|---|
| M0 | S0 and S1 seed, rulings and probes. S2 kernel, refusals, checker and E-2 Wasm hardening. S3 storage. S4 core data and tests. |
| M1 | S5 tasks and paths, S6 mock Wasm execution, S7 real adapters. |
| M2 | S8 guarded dialogs and MCP, S9 canonical agent tools and measurements, S10 ports and drafts. |
| M3 | S11 discovery and gated funding work, S12 measurement. Continue safety and performance checks throughout. |

**M0 complete at S4.** S1 supplies the specification, probes and corpus.
S2 adds the kernel and bounded scalar target. S3 stores checked graphs.
S4 adds checked workflow data. S5 through S7 implement M1 with checked
tasks, the offline source oracle, the embedded Wasm and JSPI executable
for pinned Node and Deno and the [provider adapters](docs/PROVIDERS.md).
S8 adds guarded dialogs and the MCP server. S9 adds the canonical
formatter, file check reports and [graded examples](SKILL.md).
S10 adds offline comparisons for the ranked prompt portions and rule drafts.
S11 adds `langc serve` for check, find and bounds. Each framed request
has its own admission decision. The default quotes test prices. Only the
local fixture accepts the exact sample proof for a route. The service
reuses the compiler and read-only graph. S12 adds a separate offline
counter for agent attempts and requests, settled payments and active
projects. No telemetry or measurement records enter the compiler or graph.
