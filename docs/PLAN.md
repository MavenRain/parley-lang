# parley-lang plan

[The design](../design/DESIGN.md) is the verbatim request. Section 1
records the user's S1 decisions. Sections 2 to 9 specify the work to do.
See [SPEC](../SPEC.md) for the contract, [CORPUS](CORPUS.md) for the
survey and [CAPABILITY](../probe/CAPABILITY.md) for measured limits.
S1 covered the kit sample and probes. [KERNEL](KERNEL.md) describes
the S2 port and the E-1 and E-2 checks on scalar entries.
See [DIALOG](DIALOG.md) for S8 session ownership and [MCP](MCP.md)
for the offline tooling protocol.

## 1. Rulings

- R1. "the language should not allow a program to compile that will cause
  a runtime error, period." See design section 2 and E-1 to E-11 below.
- R2. TinyCC at the revision in `PIN`, on the `tcc-wasm` kit at 5265a2a.
- R3. Only cell monads and their duals, represented computationally in
  Cubical Type Theory (design section 2).
- R4. Keep the base to the minimum for async prompt functions and their
  results (design section 1).
- R5. A Wasm executable with JSPI runs the workflow.
- R6. A codebase is one portable database of checked, resolved definitions.
  Hash Core syntax with references by target hash and store each inferred
  type. Definitions are immutable. Names are metadata.
- R7. Parse and check each submitted text once. Admit only checked data.
- R8. Change names and affected definitions atomically. Rehash dependents
  for the same type. Recheck them on a type change. Check affected tests,
  contracts and proofs before commit. Give precise refusals and support
  graph and type queries without reopening source (design section 3).
- R9. Prefer parley-lang for scripts where it fits.
- A1. Sections 7 and 8 schedule the items in design section 4.
- T1. The working name is parley-lang. The user can rename it before
  public release.

### Four S1 dialogs, 16 explicit answers on 2026-12-13

The verbatim record is in `parley-lang-work/USER-ASK.md` section 5.
Section 10 preserves the options. Only the answers below govern.

| Question | Answer | Decision |
|---|---|---|
| Q-S1-1 | Written | Store only parley-lang definitions.  Never TypeScript. |
| Q-S1-2 | a | Keep the slice order in section 9. |
| Q-S1-3 | a | Antigravity ACP, Codex and Pi share one Agent sum. |
| Q-S1-4 | a | Put the laws in Task as paths. Every eliminator respects them. |
| Q-S1-5 | a | Final text and closed usage. Decode structured text locally to a cell with a sum for the outcome. |
| Q-S1-6 | a | One closed Fault sum for all three adapters, based on the probes. |
| Q-S1-7 | a | Dialog is a cocell. The runner owns the session. |
| Q-S1-8 | b | Expose events within a turn through a stream cocell. |
| Q-S1-9 | c | One NAME.mjs embeds Wasm. Support pinned Node and Deno. NoJspi precedes prompts. |
| Q-S1-10 | Written | Pick the fastest non-lattice-based post-quantum hash |
| Q-S1-11 | a | Port the kernel, checker, database, fmt, check --json and mcp. Extend the kit Wasm writer. |
| Q-S1-12 | a | Each Agent selects ReadOnly or WorkspaceWrite. No full access. |
| Q-S1-13 | b | At most one live prompt per provider in S1. This window has closed. |
| Q-S1-14 | a | Static prompt and wall time bounds in check --json and in the launcher before dispatch. |
| Q-S1-15 | a | S10 drafts the global language and laws-first rules. The user installs them. |
| Q-S1-16 | a | Use account-wide MavenRain/.github/FUNDING.yml and placeholders pending user values. Listing needs approval. |

The Q-S1-11 source is errand-lang HEAD at survey time,
`6e2f63ef95ab55cdcb1518089db327af6e8160a0`. Use committed sources at that
revision, with parley-lang decisions. The older SQLite reference in T2
only supplies the pin and the starting point for the S1 probe.

### T2 to T4. Implementation choices and evidence

- T2. Use SQLite 3.54.1 via the TinyCC build in `PIN`. The S1 reference
  is errand-lang `8de8edd5ee4ea5e2f581be0a189ab23283ce5e56`. S1 selects
  SHA-384 under Q-S1-10. It led six candidates on this host for the
  stated mix and an assumed 128-bit generic quantum collision target.
  [Hash measurements](../probe/CAPABILITY.md#definition-hash) give the
  limits. The [S3 measurements](../probe/CAPABILITY.md#checked-definitions-and-updates)
  cover checked definitions and graph changes for format 1.
- T3. `langc build` emits **one** `NAME.mjs`. It contains the module bytes,
  entry manifest and fixed JavaScript launcher and adapter code. No sidecar
  Wasm, TypeScript or declaration file. Only the probe uses separate WAT
  and Wasm. Pinned Node v23.10.0 needs `--experimental-wasm-jspi`. Deno
  2.9.8 passed the same local promise test by default. Check both JSPI
  functions before loading a provider. SDK availability is a separate test.
- T4. The launcher is the ACP client via `@agentclientprotocol/sdk` 2.15.0.
  `agy acp` is the agent. The other interfaces are `@openai/codex-sdk`
  0.177.4 and `@earendil-works/pi-coding-agent` 1.10.0. Use published JS
  interfaces behind fixed adapters. No SDK type enters the language.
  Only Codex completed a live turn in S1. See the probe for open checks.

## 2. R1 for an async agent workflow

A program must handle every possible observation. Provider and host failures
are data. These obligations apply to the checker, writer, evaluator,
fixed launcher and adapters. [STATUS](STATUS.md) maps them to slices.

| ID | Hazard | Required behavior |
|---|---|---|
| E-1 | Kit trap sites | Port the pinned R1 checks and negative tests. Audit each trap against this kit and preserve its refusal or total result. |
| E-2 | Wasm traps | Use proven indexes and conversions, nonzero divisors and fixed memory. Loop over folds and bound stack depth. Scan output for forbidden instructions, including `unreachable`, `call_indirect` and `memory.grow`. |
| E-3 | Missing JSPI, rejected promises or reentry | Fail startup with `NoJspi` before effects. Wrap exports with `promising` and only `wait` with `Suspending`. Catch throws and rejections. Never call back into Wasm from the adapter. |
| E-4 | Agent failure | Return the shared `Fault`. Check exhaustiveness. Test every arm with injected faults. |
| E-5 | Divergence or deadlock | Structural recursion, guarded steps, finite fuel and enforced deadlines. No locks or cyclic waits. Reject an entry without finite prompt and time bounds. |
| E-6 | Lost tasks or late replies | Scope children, request cancellation, wait up to a bounded grace, invalidate leases and drain or stop local work. Consume late rejections. Remote effects may persist. |
| E-7 | Exhaustion | Bound input, reply, event size and count, decoder state, concurrency and memory. Refuse before dispatch if reservation fails. Return `Over` on excess input from an adapter. |
| E-8 | Stale or shared handles | Runner-owned streams and sessions. Validate slot generations. Close on every exit. |
| E-9 | Bad text or structure | Validate UTF-8 and input. Decode to sums with a checked target type and byte bound. |
| E-10 | Database failures | Map open, busy, full, corrupt, I/O, constraint, conflict and collision failures to closed results. Roll back and keep old names. |
| E-11 | External interruption | Report catchable interrupts when possible. R1 cannot prevent power loss, forced termination or loss of the host. |

## 3. R3. Cells, paths and duals

Admit cell families by checked formation and positivity rules. Reject
unsupported shapes with `REFUSE_CELL`. Include `List`, `Option`, `Result`
and the scoped prompt operations of `Task A`. Allow total continuations
`X -> Task A` only where justified by the formation and termination
checks. The kernel checks paths, transport and Glue.

`done` and `then` obey left and right unit and associativity. `both`
associates up to pair reassociation, commutes up to swap and has `done ()`
as unit. `first` associates and commutes on equal result types. These are
paths in Task. Every eliminator, including the evaluator, must respect
them. No observable branch tags or interleaving logs. A winner is the
first completed outcome, including a failure. A mock schedule orders
logical occurrences, including ties, independently of tree layout. Carry
that order through swaps and regrouping. Cleanup must not change the
winner. Preserve observations under these laws or refuse the composition.
See SPEC sections 6 and 9 for real scheduling and write isolation.

`TurnStream` is a guarded cocell of per-turn events ending in exactly
one result. A bounded observer runs inside that turn. It can inspect
deltas and tool notices without seeing another branch's ordering.
`Dialog` is a guarded cocell whose step consumes a reply and stops or
gives a next prompt and state. Fuel bounds the steps. Neither cocell
exposes a provider handle. MCP and the later x402 service also need
productive request steps. `check --json` reports discharged laws.

## 4. The codebase database

S3 implements this contract in [STORAGE](STORAGE.md). Store the graph
in one portable `parley.db`. Use immutable `def` rows
(key, canonical Core and resolved type), `name` (namespace, name, key),
`dep` (explicit-call and conversion dependency source and target keys),
checked conversion and resource obligations, and `law` (statement and proof).
Version the encoding and hash syntax and types with references replaced
by 48-byte target keys. Check bytes on a key hit. Refuse a collision.

- `langc add FILE` checks the batch and stages all changes in one
  transaction. No intermediate graph is visible to readers.
- For an unchanged type, rehash the affected graph without a new type
  check, and replay recorded conversion and resource/budget obligations
  that depended on unfolded values (see SPEC section 2 and O3). For a
  changed type, including a changed inference, require updated and
  checked dependents in the transaction.
- Rerun all affected tests, contracts, obligations and proofs before
  commit. On any failure or budget refusal discard the transaction.
  Report a code and the exact failing definition, contract, obligation,
  proof or type constraint. `why CODE` gives detail.
- `callers NAME` (direct 1-hop callers), `dependents NAME` (transitive
  reverse dependents; plus `refs NAME` for direct outgoing references if
  retained from the Q-S1-11 port), `type NAME` and `find SIGNATURE` query
  the database. `rename OLD NEW` changes one metadata row, independent of
  the size of the dependency graph.

## 5. The base signature

Use the forms in [FORMERS](../formers/FORMERS.md). This is the proposed
surface under the rulings. [CORPUS](CORPUS.md) tests its scope.

| Group | Types | Operations |
|---|---|---|
| B1 Text | `Text` is well-formed UTF-8 with a known byte length | Literal, append, byte length and total comparison |
| B2 Limits | `Millis` and `Bytes` wrap Nat. `NonZero` supplies checked divisors. `Limits` caps turn time, reply bytes, event size, event count and cleanup. | Checked constructors |
| B3 Prompt and reply | `Prompt` wraps Text. `Reply` pairs final text with closed `Usage`. Optional counts preserve missing values. | `prompt : Text -> Prompt`, `text : Reply -> Text`, `usage : Reply -> Usage`, `decode C : Text -> Result C DecodeFault` for a checked cell codec |
| B4 Agent | `Antigravity`, `Codex` or `Pi` with model and `ReadOnly` or `WorkspaceWrite` | Constructors, projections and exhaustive match. Refuse unenforceable modes before dispatch. |
| B5 Fault | `Fault` (one closed sum: `Refused`, `TimedOut`, `Over`, `Limited`, `Denied`, `Unavailable`, `Cancelled` and `Broken Reason` with bounded reason codes) and `DecodeFault` (invalid text, syntax, shape and size) | Exhaustive match |
| B6 Task | `Task A`, `TurnStream` (guarded cocell with semantic step `next : TurnStream -> Sum (Event, TurnStream) (Result Reply Fault)`) and `Event` | `done`, `then`, `both : Task A -> Task B -> Task (A,B)`, `first : Task A -> Task A -> Task A`, `watch : Agent -> Prompt -> Limits -> S -> (S -> Event -> S) -> (S -> Result Reply Fault -> A) -> Task A` (closed `S`, `A`), `ask : Agent -> Prompt -> Limits -> Task (Result Reply Fault)` |
| B7 Dialog | `Dialog` (guarded cocell over closed state `S`) | `dialog : (S -> Reply -> Option (Prompt, S)) -> S -> Dialog`, `step : Dialog -> Reply -> Option (Prompt, Dialog)`, `converse : Agent -> Prompt -> Limits -> Nat -> Dialog -> Task (Result (List Reply) Fault)`. See SPEC for observation during a dialog. |
| B8 Entry | `Entry`, `InputLimits` and `Exit` (`Entry` pairs `InputLimits` with `List Text -> Task Exit`; `Exit` pairs output text with a closed status) | `entry : InputLimits -> (List Text -> Task Exit) -> Entry`, bounded inputs and checked manifest |

`watch` runs a runner-driven one-pass coalgebraic fold over a bounded
turn stream through its terminal `Result Reply Fault`, keeping both
state `S` and output `A` in checked closed data free of streams,
sessions, tasks and closures. `ask` is `watch` with unit state and the
identity terminal handler. Derive `all` by folding `both`, `any` by folding
`first` over nonempty input, `retry` with fuel and panels with `all`
followed by one or more judges. Keep file, process, network, clock and
environment operations outside the base.

## 6. The run target and the launcher

- T3 fixes the file layout. Preflight the engine, inputs, permissions,
  capacities and provider dependencies. Print both bounds before sending.
- Four private imports. `start` allocates a turn slot and starts work.
  `wait` suspends until an event or terminal record is ready. `read`
  copies bounded data into fixed memory. `cancel` stops a scope. Session
  open, reuse and close are runner operations with validated generations.
- A Wasm loop starts ready branches before waiting. One stack drives a
  bounded handle table. A full queue must apply backpressure or report
  `Over`. Late callbacks cannot target reused slots.
- Compare the evaluator and mock runner on the same bounded schedules,
  including faults, ties, reordered completions, deltas and cancellation.
  Require identical observable outcomes and check the paths independently.
- Add real adapters in S7. Live prompts stay outside the gate. The S1
  allowance expired with ACP 0, Codex 1 and Pi 0 attempts. Any later
  live test needs fresh approval and an explicit count cap.

## 7. The agent surface

| A1 item | Deliverable | Slice |
|---|---|---|
| Canonical form | One spelling per operation. `langc fmt` reaches a fixed point. | S9 |
| `langc check --json` | Fix hints, `parsed`, `typed`, `laws_discharged` and both bounds for every entry | S9 |
| `SKILL.md` | Name, description and 3 to 5 graded examples, from one prompt to retry, fan-out, race and dialog | S9 |
| `langc mcp` | TinyCC server for check, add, callers, type, dependents, find, rename, why and build | S8 |
| AGENTS and README | When to use parley-lang, errand-lang or neither | S0, S9 |
| Token comparison | Reproducible counts in `docs/TOKENS.md` for matched parley-lang, Python and Rust workflows | S9 |
| Discovery | Registry draft, OpenAPI, `llms.txt`, `funding.json` and `.well-known/ai-donate.json` | S11 |
| Payment | `langc serve` and x402 test responses with prices. Candidate tools check R1, find by signature and give bounds. | S11 |
| Funding | Account-wide funding file and placeholders until user values arrive, including any AgentFund milestone | S11 |
| Measurement | Reproducible counts of agent traffic, payments and adoption | S12 |

## 8. Adoption

R9 covers scripts dominated by prompts, for example parallel review,
verification, a panel and bounded retry. Keep file and HTTP work in
errand-lang. S10 ports the ranked examples in [CORPUS](CORPUS.md).
Compare each with its original on the same synthetic inputs and mock
schedules. Report prompt and time bounds before use. S10 drafts global
guidance on language choice and writing laws first. The user installs it.

## 9. Slices

| Slice | Deliverable | Gate row |
|---|---|---|
| S0 | Kit, design and initial drafts | `make check` exits 0 |
| S1 | Rulings, local engine, SDK and SQLite evidence, hash choice, survey and specification | Offline gate passes and blocked checks are explicit |
| S2 | Port kernel and R1 checker from Q-S1-11. Harden kit Wasm writer for E-2 (fixed memory, no forbidden opcodes or unproved traps). | E-1 and E-2 negative cases and module scan |
| S3 | Port database and graph queries with Q-S1-10 key format | Round trip, rename, both update paths, O3 conversion and budget obligation replay, rollback, collision refusal and mutants |
| S4 | B1 to B5, usage, codecs, permission and event data | Evaluation vectors including decode failure and missing counts |
| S5 | Task paths, mock evaluator, scoped turn stream and static bounds | Discharge laws and test all outcomes and bound refusals |
| S6 | Extend kit writer for JSPI imports, embedded module, fixed JS launcher and mock adapter. | Both engines, fixed memory and E-2 scan preserved, zero schedule mismatches, NoJspi, E-3, E-6 and E-7 |
| S7 | Three real adapters, permission checks, stream normalization, cancel and fault injection | Test every fault with fixtures. Keep separately approved capped live tests outside the gate. |
| S8 | Dialog, converse, session ownership and MCP port | Finite guarded steps, event order, cleanup, E-8 and MCP replies |
| S9 | Port fmt and JSON checks. Write the skill, guidance and token comparison. | Fixed point, counts, hints, matching bounds and reproducible token table |
| S10 | Ranked ports and rule drafts for the user | Mock equivalence including budgets |
| S11 | Discovery and funding drafts, OpenAPI and x402 service | Validate files and fixture prices. Wait for user approval before listing. |
| S12 | Measure traffic, payments and adoption | Reproduce counts |

## 10. S1 questions and dispositions

All 16 were answered in four dialogs. The options below are historical.
Option (a) was recommended. Section 1 gives the answers, including the
two written decisions. A recommendation alone did not decide a question.

- Q-S1-1 RULED (R6, FOR USER ATTENTION). The ask says "TypeScript definitions".
  (a) The definitions are parley-lang definitions; TypeScript is only the
  language of the three SDKs behind the fixed adapter (the errand-lang and
  docket-lang rulings). (b) As (a), and `langc build` also writes a
  `.d.ts` file for the entries, so a TypeScript caller is typed. (c) The
  database stores definitions of a TypeScript subset that parley-lang
  checks.
- Q-S1-2 RULED. Slice order. (a) The order of section 9.
- Q-S1-3 RULED (R4). Providers. (a) All three behind one `Agent` sum. (b) Codex
  first; the other two after S7. (c) A subset that the USER names.
- Q-S1-4 RULED (R3). The laws of the algebra. (a) Path cells of the `Task`
  family, so the eliminator must respect them. (b) No path cells; the laws
  are theorems about the runner. (c) No `both` and no `first` in the
  family: one built-in `all` over a list.
- Q-S1-5 RULED (B3). `Reply`. (a) The final text and a closed usage record; a
  structured reply is a decode of the text into a cell type, with a sum.
  (b) The final text only. (c) As (a), and the provider gets a schema from
  the cell type.
- Q-S1-6 RULED (B5). `Fault`. (a) One closed sum for the three providers, with
  arms from the S1 probes. (b) One sum for each provider.
- Q-S1-7 RULED (B7). Turns. (a) `Dialog` as a cocell; the runner owns the
  session. (b) One-turn prompts only. (c) A session value with linear use.
- Q-S1-8 RULED. Events inside a turn (deltas, tool calls). (a) None: a reply is
  the final result, which is the minimum of R4. (b) A stream cocell.
- Q-S1-9 RULED (T3, E-3). The executable. (a) One `NAME.mjs` with the Wasm bytes
  inside, for the pinned Node; an engine with no JSPI gives `NoJspi` before
  the first prompt. (b) `NAME.wasm` and `NAME.mjs`. (c) As (a), and Deno
  too.
- Q-S1-10 RULED (R6). The definition hash. (a) Poseidon2 over BN254 Fr, as
  errand-lang, so the port is unchanged. (b) SHA-256.
- Q-S1-11 RULED. Port source. (a) The kernel, checker, database, `fmt`,
  `check --json` and `mcp` of errand-lang at HEAD; the Wasm writer grows
  from this kit. (b) A fresh build.
- Q-S1-12 RULED (B4, FOR USER ATTENTION). An agent that a workflow prompts can
  write files and run commands. (a) Each `Agent` value holds a permission
  mode from a closed sum (`ReadOnly`, `WorkspaceWrite`); there is no arm
  for full access. (b) The default of each SDK. (c) A third arm for full
  access.
- Q-S1-13 RULED (FOR USER ATTENTION). Live prompts cost money or quota. (a) S1
  probes the packages, the call shapes and the engine with no live prompt;
  live prompts start in S7 after a USER go-ahead, under a count cap. (b)
  One live prompt for each provider in S1.
- Q-S1-14 RULED (E-5). Budgets. (a) A static bound on the prompt count and the
  wall time of each entry, in `check --json` and printed by the launcher
  before the first prompt. (b) The deadlines and caps only.
- Q-S1-15 RULED (R9, FOR USER ATTENTION). The global agent rules: which scripts
  go to parley-lang and which to errand-lang, and whether the laws-first
  rule of errand-lang applies here too. (a) S10 drafts the rules and the
  USER installs them. (b) Claude installs them after a USER go-ahead in
  S10.
- Q-S1-16 RULED (A1). Prices, payee, facilitator and channels. (a) The
  account-wide `MavenRain/.github/FUNDING.yml` and placeholder values until
  the USER gives them; the registry listing waits on a USER go-ahead. (b)
  The USER gives the values in S1.
