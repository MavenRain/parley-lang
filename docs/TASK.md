# Tasks and the offline runner

S5 implements B6 and the B8 entry cells. The checker admits a complete
file with the embedded [domain](../domain/domain.lang). The runner uses
the checked values in that file. It sends no requests to a provider.

```text
make build
build/langc check test/s5/paths.lang
build/langc bounds test/s5/turns.lang leftRace
build/langc mock test/s5/turns.lang leftRace test/s5/tie.world
build/langc mock test/s5/turns.lang watched test/s5/stream.world
build/langc mock test/s5/entry.lang each test/s5/two-inputs.world go go
```

The race prints `Err Reply Fault Denied`. A refusal can finish first.
The last example runs two turns, handles both results and prints
`exit "complete" Success`. To get a diagnostic explanation, use
`build/langc why TASK_BOUND` or substitute the reported code.

## What a task describes

| Expression | Behavior |
|---|---|
| `done x` | Complete with the data value `x`. |
| `then x f` | Supply the result of `x` to a total continuation `f` that returns a task. |
| `map f x` | Use `then x (fun a => done (f a))`. |
| `both x y` | Start ready work on both sides. Join both results in argument order, including faults. |
| `first x y` | Start both competitors of one result type and take the first terminal value. Cancel outstanding work on the other side. |
| `watch a p l s step finish` | Run one bounded turn with a private cursor. Consume notices into state `s` and return the result of `finish`. |
| `ask a p l` | Use `watch` with unit state, discard the notices and keep the terminal `Result Reply Fault`. |

`first` on a product still projects the first component. A projected
function can take more arguments. A type annotation can supply the
domain of a partially applied race or the type of an empty list.

The kernel has a primitive small type `Task A`. Computation at its
points constructs descriptions. The only sequencing operation supplies
the **result** to a continuation. There is no case analysis on a task.
`fold` and `elim` on a task give `TASK_COHERENCE`. `eval` also refuses to
print task constructors hidden in data or paths. The caller of `mock`
receives only the final data. Times, branch identities, outstanding jobs
and cross-turn event order are private to the C tests.

## Nine interval cells

The [checked laws](../test/s5/paths.lang) use the following constructors.
Type arguments precede the term arguments. Here `x`, `y` and `z` have
the result types indicated by those arguments. A race uses one type.

| Constructor | Face at i0 | Face at i1 |
|---|---|---|
| `thenLeft A B a f` | `then (done a) f` | `f a` |
| `thenRight A x` | `then x done` | `x` |
| `thenAssoc A B C x f g` | `then (then x f) g` | `then x (fun a => then (f a) g)` |
| `bothSwap A B x y` | `map swap (both x y)` | `both y x` |
| `bothAssoc A B C x y z` | `map assoc (both (both x y) z)` | `both x (both y z)` |
| `bothLeft A x` | `map second (both (done unit) x)` | `x` |
| `bothRight A x` | `map first (both x (done unit))` | `x` |
| `firstSwap A x y` | `first x y` | `first y x` |
| `firstAssoc A x y z` | `first (first x y) z` | `first x (first y z)` |

Here `swap` and `assoc` name the ordinary pair functions written out in
the domain. Each interval constructor checks its telescope against its
own embedded pair of faces. Both components must have the same Task
type. The kernel computes the selected face on restriction to an end
and retains the cell in the interior. The user cannot supply a new
pair of endpoints. An outer path can also use `cong` to carry a cell
under a continuation. Ordinary conversion checks still apply to the
line, telescope and nested proofs. Two equal-looking requests count
twice. There is no idempotence rule.

## Scoped observation

A turn uses the [S4 data](DATA.md). With state type `S` and result
type `A`, the handlers have these types.

```text
step   : S -> Event -> S
finish : S -> Result Reply Fault -> A
```

The state and result must be closed first-order data. The checker
examines both sides of a sum, the elements of empty containers, all
type parameters and every constructor field. It accepts Text, Nat,
Flag, Unit, NonZero, fixed Fin, products, sums, options, lists and
uniform point cells in Type 0 with independent data fields. A direct
uniform recursive field refers to the same checked signature. Indexed,
mutual, dependent, path, function and cocell fields are outside this
fragment. The signature walk has a depth limit of 64 and a work limit
of 8192. Abstract small result variables are useful in the path laws.
The data check runs again at specialization, including under products
and paths and at an intermediate `done` whose value is discarded.
Observer state and result must already be closed at `watch`.

The guarded `TurnStream` is internal to [mock.c](../src/front/mock.c).
Every step consumes one notice and decreases the remaining count,
or closes the cursor with the sole terminal. The program has no raw
`next` and cannot copy the stream, skip the terminal or store a session.
A cancelled competitor loses its cursor and has no further callbacks.

- A Delta appends its UTF-8 bytes to provisional text. A Snapshot
  replaces that text. A Tool carries just the kind and phase tags
  and costs two bytes in the mock. Each accepted notice reaches
  `step` once, in turn order.
- A notice over either cap ends the turn with `Over` before invoking
  `step`. An empty Delta still uses a slot. The terminal always has its
  own slot. An Ok reply over its final text cap also gives `Over`.
  Fault tags and bounded usage metadata have their own fixed fields.
- Zero notices are valid. A successful final reply supplies its own
  authoritative Text and Usage. The runner ignores duplicate terminals
  and late records. It does not turn a fault into an implicit retry.

[turns.lang](../test/s5/turns.lang) defines `watched` with a list
accumulator. The four accepted notices appear in reverse order. Its
provisional text is `x水` and the final reply is `final`.

## Write a world

Pass a UTF-8 file to `langc mock FILE NAME WORLD [ARGS...]`. Comments
start with `#`. A world contains at most 1 MiB, 8192 nonempty records
and 64 turns. The data words are names of checked definitions in FILE.
For example, [tie.world](../test/s5/tie.world) contains these records.

```text
turn 50 bot a 10
turn 11 bot b 20
turn 32 bot c 30
at 50 3 okA
at 11 3 denied
at 32 3 broken
```

- `turn ID AGENT PROMPT CLEANUP` declares one logical occurrence with
  an Agent, a Prompt and a cleanup delay in ms. IDs are unique positive
  32-bit unsigned numbers. All times are unsigned 32-bit integers.
- `at ID OFFSET ITEM` assigns an Event or a Result Reply Fault at
  OFFSET ms from that turn's start. Declare the ID first. Offsets for
  an ID cannot decrease. Rows for different IDs may interleave.
- A turn uses the first unused declaration matching its checked agent
  and prompt. For repeated requests, the order of matching declarations
  assigns the distinct occurrences. When swapping indistinguishable
  requests, transport their declarations with them. Keep each ID,
  cleanup delay and all its records together. This is an assignment
  of the same world, including ties. For distinct requests the same
  file works unchanged.
- The reader checks the full table before starting work. Unknown names,
  ill-typed rows, bad times and missing assignments give `MOCK_WORLD`.
  An unused declaration is allowed. A declared turn with no terminal
  before its deadline yields `TimedOut`, including an exact deadline tie.

The scheduler starts the ready work in both branches before waiting.
It advances the earliest ready cursor by absolute virtual time and then
by smaller occurrence ID. Records with the same ID and time keep their
original order. A zero-offset continuation is eligible only after the
completion that enabled it. Two immediate pure completions without a
new turn use a structural order on closed results. In particular the
smaller constructor name wins between two different Fault constructors.
The comparison never relies on a printed prefix.

A join retains the later completion and delivers both results in
argument order. A race passes the winning completion unchanged to its
parent. An immediate pure continuation inherits the preceding stamp.
Cancel pending turns under the loser. Settlement for cancellation,
timeout or overflow takes at most the smaller of CLEANUP and the
cleanup cap. That work can overlap the continuation. It cannot change
the winner. Any race with a possible WorkspaceWrite is refused. A
parallel join with possible turns on both sides also requires ReadOnly.
Use `then` for ordered writes. The mock performs no external writes.
The [provider launcher](PROVIDERS.md#limits-and-failures) waits for
confirmed settlement before starting a conflicting turn. Failure to
establish isolation supplies `Denied` without sending that prompt.

## Static bounds

`langc bounds FILE NAME` prints `P` and `W` for a bounded definition.
`langc check FILE` enforces the same calculation. For example
`leftRace`, `rightRace` and `reorderedRace` each print
`P=3 W=20059ms`. The following accounting rules apply to the **virtual
mock clock**. W makes no guarantee about elapsed time on a real host.

| Description | Prompts | Extra virtual ms |
|---|---:|---:|
| `done` | 0 | 0 within the local evaluator allowance |
| `watch` or `ask` | 1 | 2 + turn deadline + event count cap + cleanup cap |
| `converse` or `watchDialog` | n | n times the same turn cost |
| `then`, `both`, `first` | Sum | Sum, including a losing competitor |
| Open finite match | Maximum over arms | Maximum over arms |
| Entry arguments | 0 | count cap times (1 + per-argument byte cap) |

Add 20002 ms once per execution. Launch and shutdown each cost 1 ms.
Local evaluation reserves 20 million ticks at one virtual microsecond
per tick. Each turn includes 1 ms for setup, 1 for its terminal and
1 per possible notice. A run checks the charged time including expiry,
settlement, actual argument bytes and evaluator ticks against W.
The examples use `10 + 4 + 3 + 2 = 19` ms per turn.

[task.c](../src/front/task.c) analyzes normalized terms. It keeps pure
results and pairs, uses fresh unknown values for a watch or a race,
applies each continuation and checks every arm of a supported open
match. Unknown recursive folds, unresolved Kan terms and unknown
limits or permissions are refused. A parametric combinator is a
library value. Its known work is checked and each concrete use is
analyzed again. It has no independent launch budget. The runner accepts
a closed Task or Entry.

An Entry pairs InputLimits with `List Text -> Task Exit`. Exit carries
output Text and either Success or HandledFailure. The checker applies
the body to every possible input length, from zero through the cap,
with fresh symbolic Text elements. The runner checks the argument count,
each UTF-8 length and the encoding before running the body. The maxima
are 64 arguments and 65536 bytes each. See [entry.lang](../test/s5/entry.lang).

The limits below bound the source runner. A host refusal never becomes
a generated model fault.

- At most 64 prompts, W at most 4294967295 ms, and at most 512 MiB
  for events, replies and retained session payloads. The event
  allowance is the product of the count and byte caps. If any site
  can reuse a session, reserve another `P * 65536 + replyBytes` for
  history. Use the full entry bounds, including sequential prompts.
  Each dialog charges all n turns and at most n minus one continuing
  steps for positive n. Step and handler evaluation use the local
  tick budget.
  The final reply allowance is independent. The runner checks remaining
  slots, payload bytes and time before starting each occurrence.
- A task walk permits 8192 nodes at depth up to 256. The evaluator and
  schedule use the bounded compiler arena. Complete CLI output is limited
  to a 16 MiB buffer including printer headroom. Refuse an unprintable
  value instead of returning a prefix. These implementation limits also
  apply during analysis of an individual input length.
- [Storage](STORAGE.md) keeps the task budgets and replays them along
  with proof obligations. [Validation](VALIDATION.md) covers fresh and
  incremental admission, scheduling and malicious or invalid inputs.

## What remains

The scalar ABI still covers only closed scalar exports. A build with a
bounded Task or Entry and a `.wasm` output path with no scalar export
fails before opening its output. [S6](WORKFLOW.md) compiles a checked
`Entry` to one `NAME.mjs` with embedded validated Wasm, ABI 1
layout, fixed memory, preflight, JSPI supervision and a mock adapter
cross-checked against this source oracle on pinned Node and Deno.
[S7](PROVIDERS.md) adds adapters, mode checks, split UTF-8 input and
provider accounting. [S8](DIALOG.md) adds guarded dialogs, session
lifetime and the [offline MCP server](MCP.md).
[S9](TOOLS.md) adds formatting and `check --json`. Physical provider deadlines and
billing guarantees remain outside the offline model. A prompt bound
alone cannot bound tokens or charges.
