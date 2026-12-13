# parley-lang plan

This file holds the rulings, the reading of the no-runtime-error rule for an
async agent workflow, the reading of the type-former rule, the codebase
database, the base signature, the run target, the agent surface, the
adoption plan, the slices and the open questions. `design/DESIGN.md` is the
only source of the rulings. Each row that says "reading" is not ruled. S1
rules it.

## 1. Rulings

- R1 (no runtime error). "the language should not allow a program to
  compile that will cause a runtime error, period." (DESIGN.md, section 2.)
- R2 (host). TinyCC. PIN: tcc 0.9.28rc 2026-09-04 mob@0fb54300. Kit:
  lang-template `hosts/tcc-wasm` at 5265a2a.
- R3 (type formers). Only cell monads and their duals, as Cubical Type
  Theory represents them computationally. (DESIGN.md, section 2.)
- R4 (base types and operations). Only the minimum that expresses an async
  algebra of functions that accept prompts and return the results of those
  prompts. The providers are the Antigravity ACP SDK, the Codex SDK and the
  Pi Agent SDK. The ask joins them with "and/or", so a subset is permitted.
  (DESIGN.md, section 1.)
- R5 (target). A WASM+JSPI executable that executes the async workflow.
  (DESIGN.md, section 1.)
- R6 (codebase database). A codebase is a database of typed, resolved,
  checked definitions in one portable file (like Turso). The key of a
  definition is the hash of its syntax tree, with each reference replaced
  by the hash of its target and each inferred type resolved and stored.
  Names are metadata: a namespace maps names to hashes. The definition at a
  hash never changes. A rename repoints one name in constant time. The
  ask says "TypeScript definitions"; Q-S1-1 reads that word.
- R7 (text is input). The implementer writes text, as in Unison scratch
  files. The compiler parses and checks the text once. When the text
  passes, its definitions go into the database. (DESIGN.md, section 1.)
- R8 (transactions). A change adds a new definition and repoints its name.
  Same type: the dependents are rehashed without a new type check, and the
  affected tests, contracts and proofs must pass before the commit. New
  type (an inferred return type that shifts too): the commit waits until
  each affected dependent is updated and checked. No reader sees a state
  between two commits. A failed transaction names the exact definition,
  contract or type constraint at fault. Agents query callers, types,
  dependents and definitions with a matching signature, and do not read
  files again. (DESIGN.md, section 3.)
- R9 (preference). Agents prefer parley-lang for scripting where possible.
  (DESIGN.md, section 1.)
- A1 (agent criteria). The items of DESIGN.md section 4 are deliverables.
  Sections 7 and 8 place each one.
- T1. The name is parley-lang (my choice; the USER can rename it before the
  repo goes public). A parley is a talk between parties: prompts go out and
  replies come back.

Readings for S1 (not ruled):

- T2 (database engine). The SQLite amalgamation, built by TinyCC, as in
  errand-lang. Turso reads the SQLite file format. The Turso engine is
  Rust, so the TinyCC host cannot build it.
- T3 (executable). `langc build` writes one Wasm module and one launcher.
  The module imports the adapter functions of section 6 and exports each
  entry. The launcher is a fixed ES module that `langc` writes. It wraps
  the one suspending import with `WebAssembly.Suspending` and each entry
  with `WebAssembly.promising`. Q-S1-9 rules the file form and the engine.
- T4 (SDK names). These are hypotheses, not facts. S0 opened no network.
  "Codex SDK" is the TypeScript package that drives the Codex CLI. "Pi
  Agent SDK" is the TypeScript SDK of the Pi coding agent. "Antigravity ACP
  SDK" is the client side of the Agent Client Protocol TypeScript SDK, with
  Antigravity as the agent process. The S1 probes give the package name,
  the version, the call shape, the cancel call and the fault surface of
  each one.

## 2. The reading of R1 for an async agent workflow

A workflow sends prompts to agents, and agents fail. R1 does not forbid
that. R1 forbids a program that the compiler accepts and that then stops
with an error. So each failure of an agent is a typed value, and the
checker refuses a program that does not handle each arm. Reading, ruled in
S1:

| # | Runtime error class | Removal |
|---|---|---|
| E-1 | The trap sites of the kit (T-1 to T-10 of errand-lang `docs/PLAN.md` section 2) | The errand-lang removal, ported (Q-S1-11) |
| E-2 | Wasm traps: `unreachable`, integer division by zero, a truncation out of range, a memory access out of bounds, a `call_indirect` fault, stack exhaustion, a refused `memory.grow` | The writer emits no `unreachable` and no `call_indirect`. Division takes a `NonZero` divisor. The memory has one fixed size (E-7), so the module has no `memory.grow`. Folds compile to loops, so the stack depth is static. A scan of the emitted module is a gate row |
| E-3 | JSPI faults: a rejected promise that enters the module as an exception; a suspension with a JS frame between the export and the import; an engine with no JSPI | The adapter is total: it catches each throw and each rejection and gives a `Fault` code. The module imports only the adapter, and the adapter never calls the module. The launcher tests for JSPI before the first prompt, and gives the exit record `NoJspi` with no effect (Q-S1-9) |
| E-4 | Agent faults: no provider, no credentials, a rate limit, a refusal, a time-out, a reply that is too large, a protocol fault, a provider process that dies | Each `ask` gives `Result Reply Fault`. `Fault` is one closed sum (Q-S1-6). The checker refuses a match that does not handle each arm |
| E-5 | Divergence and deadlock | Recursion is structural only. Each loop is a fold over finite data or over a `Nat` fuel. Each `ask` has a deadline. The algebra has no channel, no lock and no shared cell, so a task cannot wait on a task that waits on it. The checker gives a static bound on the prompt count and on the wall time of each entry (Q-S1-14) |
| E-6 | Orphan tasks, an unhandled rejection, a late reply | Concurrency is structured: `both` and `first` own their branches. `first` cancels the loser and waits for it to settle before it continues. A provider that cannot cancel gets a detach, and the adapter drops its late reply |
| E-7 | Out of memory | Each reply has a byte cap in the call and an `Over` arm. The checker computes a peak bound for each entry. The module declares that memory size as both minimum and maximum, so the engine reserves it at start |
| E-8 | A stale or shared session handle | The program never holds a session handle. The runner owns it (section 3, duals) |
| E-9 | Decode faults: reply text that is not UTF-8, an argument that is not well-formed text, a structured reply that does not match its type | Each decode gives a sum |
| E-10 | Database faults (busy, full, corrupt) | Each database call gives a sum (`Ok`, `Busy`, `Full`, `Corrupt`), as errand-lang E-11 |
| E-11 | Faults from outside the process (kill, power loss, a full machine) | Out of R1: the accepted program does not cause them. The launcher records an interrupt in its exit record |

The adapter and the launcher are JS, and R1 covers them too. They are
fixed text that `langc` writes, with no branch that depends on the
program. A fault-injection test reaches each `Fault` arm of each provider.

## 3. The reading of R3: tasks are a cell monad, dialogs are its dual

Data. The cell reading of errand-lang carries over (row CM: a `family`
with a type parameter, the parameter is the one field of one generator,
and each other field is closed base data, the family at its own
parameters, or a path in it; else `REFUSE_CELL`). `List`, `Option` and
`Result` are cells.

Effects. A workflow of type `Task A` is the free monad over the prompt
signature (section 5): a cell monad. The point cells are `done`, `ask`,
`both` and `first`. The continuation field of a node has the type
`X -> Task A`, as errand-lang ruled for `Script` (its Q-S1-3 (b)). The
tree is inductive and each continuation is total, so each task ends after
a finite number of prompts.

The async algebra. The laws of the algebra are the path cells of `Task`
(Q-S1-4). `both` is commutative up to the swap of its pair and associative,
and `done` is its unit. `first` is commutative and associative. `then`
obeys the three monad laws. The eliminator of `Task` must respect each
path, so no program can observe which branch of `both` settled first. Only
`first` reads the order of the world, and its result type has no arm that
names the winner.

Duals. A dialog with one agent is a cocell: the final coalgebra of
`Reply -> Option (Prompt, Dialog)`. It is a Mealy machine on the program
side. The runner holds the session of the provider and feeds each reply to
the machine. A `Nat` fuel bounds the turns. `langc mcp` and the x402
endpoint are cocells too. Corecursion must be guarded, so each step ends
(E-5).

Paths. The Cubical TT kernel gives paths, transport and Glue. Laws are
paths. `langc check --json` counts the laws that it discharges.

## 4. The codebase database

Reading: the errand-lang database, ported (Q-S1-11). One SQLite file,
`parley.db`. Tables: `def` (hash, Core term, resolved type), `name`
(namespace, name, hash), `dep` (from hash, to hash) and `law` (hash,
statement, proof term). The hash of a definition covers its Core syntax
tree with each reference replaced by the hash of its target (Q-S1-10).

- `langc add FILE` parses and checks the text once. It adds each new
  definition and repoints each name in one SQLite transaction.
- Same type: the dependents get new hashes with no new type check. Each
  affected law runs again before the commit.
- New type: the transaction lists each dependent that it breaks. It
  commits only when the same text gives each one a new checked definition.
- A refusal names one definition, law or type constraint, with a code.
  `langc why CODE` gives the detail on demand.
- Queries: `langc callers NAME`, `langc type NAME`, `langc deps NAME`,
  `langc find SIGNATURE`. Each one reads the database, not the text.
- `langc rename OLD NEW` changes one row of `name`.

## 5. The base signature

The formers of `formers/FORMERS.md` give products, sums, `Option`, `List`
and `Nat`. The base adds only these groups. Each row is a reading.

| Group | Types | Operations |
|---|---|---|
| B1 Text | `Text` (well-formed UTF-8 with a known byte length) | literals, append, length, total comparison |
| B2 Limits | `Millis`, `Bytes` (newtypes of `Nat`), `NonZero` | literals; a `Limits` record holds the deadline and the reply cap of one `ask` |
| B3 Prompt and reply | `Prompt` (a newtype of `Text`), `Reply` (the final text of one turn, Q-S1-5) | `prompt : Text -> Prompt`, `text : Reply -> Text` |
| B4 Agent | `Agent`: a closed sum with one arm for each provider (Q-S1-3). Each arm holds a closed record: the model name and the permission mode (Q-S1-12) | constructors only |
| B5 Fault | `Fault`: a closed sum. Draft arms: `Refused`, `TimedOut`, `Over`, `Limited`, `Denied`, `Unavailable`, `Cancelled`, `Broken Text` | match only |
| B6 Task | `Task A` (section 3) | `done`, `then`, `ask : Agent -> Prompt -> Limits -> Task (Result Reply Fault)`, `both : Task A -> Task B -> Task (A, B)`, `first : Task A -> Task A -> Task A` |
| B7 Dialog | `Dialog` (section 3, Q-S1-7) | `converse : Agent -> Prompt -> Limits -> Nat -> Dialog -> Task (Result (List Reply) Fault)` |
| B8 Entry | an entry has the type `List Text -> Task Exit`; `Exit` holds one output `Text` and one arm of a closed status sum | none |

Derived in the language, not in the base: `all` over a list (a fold of
`both`), `any` over a non-empty list (a fold of `first`), `retry` with a
`Nat` fuel, and a judge panel (`all`, then one `ask`).

The base has no file, process, network, clock or environment operation. An
agent does that work in its own turn. errand-lang does it for a script.

## 6. The run target and the launcher

- The module has four imports. `start` gives a prompt to a provider and
  returns a handle at once. `wait` suspends until one live handle settles,
  and returns that handle and its outcome code. `read` copies the reply
  bytes into the memory, below the cap. `cancel` stops one handle. Only
  `wait` is a suspending import.
- The runner inside the module is a loop over the `Task` tree. It starts
  each ready `ask`, then calls `wait`. So the two branches of `both` run at
  the same time on one Wasm stack.
- The checker gives a bound on the live handles of each entry. The handle
  table has that fixed size.
- The kit evaluator is the reference. It takes a schedule: the replies of
  a mock world and the order in which they settle. The mock adapter takes
  the same schedule. A gate row runs each schedule up to a bound in the
  evaluator and in the module, with 0 mismatches. This row also tests the
  path cells: two schedules that differ only in the order inside `both`
  give the same result.
- The real adapters for the three SDKs come after the mock (S7). A live
  prompt costs money, so each live test has a prompt count cap (Q-S1-13).

## 7. The agent surface

| A1 item | Deliverable | Slice |
|---|---|---|
| One canonical form, `langc fmt` | One spelling for each operation; `fmt` is a fixed point | S9 |
| `langc check --json` | Fix hints and the counts `parsed`, `typed`, `laws_discharged`, and the prompt and time bounds of each entry | S9 |
| `SKILL.md` | Name and description frontmatter; 3 to 5 graded examples (one prompt, a retry, a fan-out, a race with a fallback, a review dialog) | S9 |
| `langc mcp` | An MCP server in TinyCC: `check`, `add`, `callers`, `type`, `deps`, `find`, `build` | S8 |
| `AGENTS.md`, README table | When to use parley-lang, errand-lang or neither (drafts in S0) | S0, S9 |
| Token comparison | `docs/TOKENS.md`: the same workflows in parley-lang, Python and Rust, with a reproducible count | S9 |
| Discovery | An MCP registry entry, an OpenAPI description, `llms.txt`, `funding.json`, `.well-known/ai-donate.json` | S11 |
| Payment | `langc serve`: x402 endpoints with the price in the 402 response. Draft tools: check a workflow against R1, find a definition by signature, give the prompt and time bounds of a workflow | S11 |
| Funding rails | `MavenRain/.github/FUNDING.yml` now; an AgentFund milestone waits on the USER (Q-S1-16) | S11 |
| Measurement | Counts of agent traffic, payments and adoption | S12 |

## 8. Adoption: how agents come to prefer parley-lang

- The scope of R9 is the script whose work is prompts to agents: a
  fan-out, a review and verify pipeline, a judge panel, a retry loop.
  Today those are JS workflow scripts, Python and shell around agent CLIs.
- S1 surveys that corpus on this computer (`docs/CORPUS.md`) and ranks the
  port targets.
- S10 ports the top targets. Each port must agree with its old script on
  the mock world.
- The value in agent terms: the compiler gives the prompt count bound and
  the time bound before the first prompt, and no accepted workflow stops
  part of the way through a fan-out.
- The agent rules (which language for which script) change global agent
  behavior. Q-S1-15 rules who installs them.

## 9. Slices

| Slice | Deliverable | Gate row |
|---|---|---|
| S0 | Seed from lang-template `tcc-wasm`; DESIGN, PLAN, README and AGENTS drafts | `make check` exit 0 |
| S1 | Q-S1 rulings; the JSPI probe on the pinned engine; the three SDK probes (T4); the SQLite probe; the corpus survey; `SPEC.md` and `probe/CAPABILITY.md` filled | each probe has a recorded result |
| S2 | The Cubical TT kernel and the R1 checker, ported; E-1 and E-2 | each old trap test refuses or gives a typed result; the module scan finds no trap site |
| S3 | The codebase database, ported; `callers`, `type`, `deps`, `find` | export then add gives the same hashes; a rename is one row; the mutants turn rows red |
| S4 | Base groups B1 to B5 (check and eval) | the vectors of each group pass in eval |
| S5 | `Task`, the async algebra and its path cells; the evaluator with a mock world and schedules | each law is discharged; each `Fault` arm is reached |
| S6 | The Wasm writer with the four imports; the launcher; the mock adapter; E-3, E-6 and E-7 | the schedule grid, 0 mismatches; the memory size is fixed |
| S7 | The real adapters; fault injection; cancel | each `Fault` arm of each provider is reached; live prompts stay under the cap |
| S8 | The dual: `Dialog`, `converse`, `langc mcp` | MCP calls answer; each step ends |
| S9 | `fmt`, `check --json`, `SKILL.md`, `AGENTS.md`, the README table, `docs/TOKENS.md` | `fmt` fixed point; the token table is reproducible |
| S10 | Adoption (section 8): the ports and the agent rules | each port agrees with its old script on the mock world |
| S11 | Discovery and funding files, the OpenAPI description, `langc serve` with x402, the registry entry (the listing waits on the USER) | the 402 response carries the price; the files validate |
| S12 | Measure agent traffic, payments and adoption | the counts are reproducible |

## 10. Open questions for S1

Each question has a recommended answer (a). S1 asks them as multiple
choice. Q-S1-1, Q-S1-12, Q-S1-13 and Q-S1-15 are FOR USER ATTENTION.

- Q-S1-1 (R6, FOR USER ATTENTION). The ask says "TypeScript definitions".
  (a) The definitions are parley-lang definitions; TypeScript is only the
  language of the three SDKs behind the fixed adapter (the errand-lang and
  docket-lang rulings). (b) As (a), and `langc build` also writes a
  `.d.ts` file for the entries, so a TypeScript caller is typed. (c) The
  database stores definitions of a TypeScript subset that parley-lang
  checks.
- Q-S1-2. Slice order. (a) The order of section 9.
- Q-S1-3 (R4). Providers. (a) All three behind one `Agent` sum. (b) Codex
  first; the other two after S7. (c) A subset that the USER names.
- Q-S1-4 (R3). The laws of the algebra. (a) Path cells of the `Task`
  family, so the eliminator must respect them. (b) No path cells; the laws
  are theorems about the runner. (c) No `both` and no `first` in the
  family: one built-in `all` over a list.
- Q-S1-5 (B3). `Reply`. (a) The final text and a closed usage record; a
  structured reply is a decode of the text into a cell type, with a sum.
  (b) The final text only. (c) As (a), and the provider gets a schema from
  the cell type.
- Q-S1-6 (B5). `Fault`. (a) One closed sum for the three providers, with
  arms from the S1 probes. (b) One sum for each provider.
- Q-S1-7 (B7). Turns. (a) `Dialog` as a cocell; the runner owns the
  session. (b) One-turn prompts only. (c) A session value with linear use.
- Q-S1-8. Events inside a turn (deltas, tool calls). (a) None: a reply is
  the final result, which is the minimum of R4. (b) A stream cocell.
- Q-S1-9 (T3, E-3). The executable. (a) One `NAME.mjs` with the Wasm bytes
  inside, for the pinned Node; an engine with no JSPI gives `NoJspi` before
  the first prompt. (b) `NAME.wasm` and `NAME.mjs`. (c) As (a), and Deno
  too.
- Q-S1-10 (R6). The definition hash. (a) Poseidon2 over BN254 Fr, as
  errand-lang, so the port is unchanged. (b) SHA-256.
- Q-S1-11. Port source. (a) The kernel, checker, database, `fmt`,
  `check --json` and `mcp` of errand-lang at HEAD; the Wasm writer grows
  from this kit. (b) A fresh build.
- Q-S1-12 (B4, FOR USER ATTENTION). An agent that a workflow prompts can
  write files and run commands. (a) Each `Agent` value holds a permission
  mode from a closed sum (`ReadOnly`, `WorkspaceWrite`); there is no arm
  for full access. (b) The default of each SDK. (c) A third arm for full
  access.
- Q-S1-13 (FOR USER ATTENTION). Live prompts cost money or quota. (a) S1
  probes the packages, the call shapes and the engine with no live prompt;
  live prompts start in S7 after a USER go-ahead, under a count cap. (b)
  One live prompt for each provider in S1.
- Q-S1-14 (E-5). Budgets. (a) A static bound on the prompt count and the
  wall time of each entry, in `check --json` and printed by the launcher
  before the first prompt. (b) The deadlines and caps only.
- Q-S1-15 (R9, FOR USER ATTENTION). The global agent rules: which scripts
  go to parley-lang and which to errand-lang, and whether the laws-first
  rule of errand-lang applies here too. (a) S10 drafts the rules and the
  USER installs them. (b) Claude installs them after a USER go-ahead in
  S10.
- Q-S1-16 (A1). Prices, payee, facilitator and channels. (a) The
  account-wide `MavenRain/.github/FUNDING.yml` and placeholder values until
  the USER gives them; the registry listing waits on a USER go-ahead. (b)
  The USER gives the values in S1.
