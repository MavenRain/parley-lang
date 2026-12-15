# Host capability probe for parley-lang

2026-12-13, Apple M2 Pro, AArch64 Darwin. The [design](../design/DESIGN.md)
and [S1 rulings](../docs/PLAN.md#1-rulings) govern the later compiler.
The driver tested here was the kit from `parley-lang` S0 commit
`023e320782feb937a7f849515d99d83d17032f4d` (seeded from `lang-template`
`tcc-wasm` at `5265a2a`), built with TinyCC
`0.9.28rc 2026-09-04 mob@0fb54300`. Only the sample runs. Probe success
does not establish R1 or implement the SDK adapters.

Run commands from the repository root. `make build` prepares the kit.
`make probes` checks [JSPI](#jspi) and [SQLite](#sqlite) offline.
`make check` also runs the kit gate. `make probe-hash` times the optional
[hash comparison](#definition-hash). Never put a live turn in the gate.
The local evidence directory is `parley-lang-work/s1/`. `kit.log` gives
the commands, outputs and exit codes for sections 1 to 10. The fixtures
are beside it. Paths to disposable outputs can be replaced by paths in
a new temporary directory.

**Measured** means observed on this host. **Documented** means supported
by the linked documentation or versioned source. **Proposed** describes
the implementation to test in a later slice. **Blocked** records a
specific missing capability or authorization. No pass is inferred for a
blocked or untested check.

## Questions

Each host must answer these questions. Each answer is one numbered section
below. An answer sets the status of a former in `formers/tcc-wasm.md`.

| Question | Section | Formers |
|---|---|---|
| Which commands check a file, print a normal form, build and run? | 1 | all |
| Does the host take several files, or must the driver join them? | 2 | all |
| Which recursion does the host accept, and how does it refuse the rest? | 3 | F6, F7 |
| Which `Nat` primitives exist? Does `Nat` have an eliminator? | 4 | F6, F7 |
| How does a result leave the host? | 5 | target |
| What do check and build cost (time and resident memory) at N = 100 and N = 1000? | 6 | all |
| Can a family take a parameter? Can a constructor of such a family appear in a term? | 7 | F4, F12, F15 |
| Can a program project a Sigma? Does the kernel accept Sigma eta? | 8 | F11 |
| How does a program use equality: transport, cong, an index type? | 9 | F12, F13 |
| How does the host report an axiom? | 10 | R2 |

## 1. Commands

Measured with `examples/entries.lang`. Here `sample.wasm` is a disposable
output. The first three commands target the kit compiler built by
`make build`. The fourth uses the existing kit harness.

| Command | Expected and observed | Exit |
|---|---|---:|
| `build/langc check examples/entries.lang` | `ok` | 0 |
| `build/langc eval examples/entries.lang square 7` | Normalized scalar `49` | 0 |
| `build/langc build examples/entries.lang -o sample.wasm` | Writes module, no compiler output | 0 |
| `/opt/homebrew/bin/node test/run-wasm.mjs sample.wasm square 7` | `49` | 0 |
| `build/langc check --json examples/entries.lang` | `USAGE`, too many arguments | 2 |

The help lists check, eval, ir, abi and build. For first-order entries
(`Nat`/`Flag` parameters and result), `eval` prints a scalar (`Nat`,
`0`/`1` for `Flag`, or `trap` with `EVAL_OVERFLOW` on stderr). Documented
in `src/front/check.c` and `src/front/eval.c`, and exercised by
`test/eval/expect.txt` and `test/review.sh`, `eval` on non-entry
definitions invoked with zero CLI arguments prints the surface-syntax
normal form (lists, pairs, sums, Sigma packs, domain constructors,
lambdas and types) via `value_print`, failing with `EVAL_ARGS` (exit 2)
if arguments are passed to a non-entry or `EVAL_PRINT` (exit 1) when
exceeding printer limits (`PRINT_MAX` = 65536 bytes with a 4-byte
truncation reserve, `PRINT_DEPTH_MAX` = 200). There is no separate
axiom-list command. `check --json` belongs to the later port.

## 2. Several files

Expected a single input. `build/langc check examples/entries.lang
examples/sigma.lang` gave `USAGE`, too many arguments, exit 2.
`check import.lang` on `import entries` gave `PARSE_EXPECT` at 1:1,
exit 1. For the kit join declarations in dependency order after the
embedded domain. R6 to R8 will instead resolve against a snapshot.

## 3. Recursion and totality

`square` uses a Nat fold and gave 49 on 7. Explicit recursion, self
reference, forward reference and a two-name cycle should all be refused.
`build/langc check` on `test/check/rec.lang`, `self.lang`, `later.lang`
and the local `mutual.lang` respectively gave exit 1 and these lines.

```text
langc: REFUSE_REC: loop: def rec is refused (rule R3); use fold or unfold
langc: REFUSE_REC: loop: loop is this definition or a later one; a definition can use only earlier ones (rule R3)
langc: REFUSE_REC: early: late is this definition or a later one; a definition can use only earlier ones (rule R3)
langc: REFUSE_REC: f: g is this definition or a later one; a definition can use only earlier ones (rule R3)
```

The codes here use the kit's local rule numbers. The project R1 to R9
are in PLAN. Bounded unfolding into List is documented in
[the host matrix](../formers/tcc-wasm.md).

## 4. Nat

The primitive table in `src/front/check.c` gives `natAdd`, `natSub`,
`natMul`, `natEq` and `natLe`. Use `fold step zero n` for iteration.
Measured `discount 1 3` gave 0 in eval and Wasm, exit 0. The literal
`18446744073709551615` checked and the exported constant in `bound.lang`
returned that value through Node. One more in `large.lang` gave
`LEX_NAT_RANGE`, exit 1, as expected.

**R1 gap.** On the accepted sample, `addPrice 18446744073709551615 1`
gave `EVAL_OVERFLOW` and `trap`. The Wasm harness printed `trap` too.
Both commands exited 0. S2 must reject the unsafe operation or give a
checked total result. A matching pair of traps cannot pass the new gate.

## 5. How a result leaves the host

Eval prints a scalar for first-order entries and a surface-syntax normal
form for non-entry definitions invoked with zero CLI arguments (subject
to `EVAL_PRINT` limits). Build writes a binary module with first-order
exports. `test/run-wasm.mjs` instantiates it with no imports and prints
unsigned 64-bit results. It catches a Wasm runtime error and prints
`trap`. The future embedded launcher, exit record and imports are T3.

## 6. Cost

Generate N independent definitions with `jot -w 'def f%d : Nat := 42'
100 1` and again with `1000 1`. Save each output as one source file.
Run check, build and the Node harness on the final export (`f100` or
`f1000`), using `python3 -P probe/guard.py --rss-mb 512 --timeout 20 --`
before each command. Expected `ok`, a module and `42`. Observed all three
at both sizes, six exits 0. Each cell gives seconds and peak child
resident MiB, from `wall_s` and `peak_child_mb`.

| Step | N = 100 | N = 1000 |
|---|---:|---:|
| Check | 0.023, 1.8 | 0.027, 4.0 |
| Build | 0.031, 2.3 | 0.027, 4.7 |
| Run | 0.154, 41.8 | 0.051, 42.3 |

One observation per cell, with a source survey running on the same
machine. Startup, cache effects and contention matter. These times are
observations only. They cannot establish static workflow bounds.

## 7. Parametric families

As expected, `check poly.lang` refused a program declaration of
`family Box (A : Type 0) := box (value : A)` with `REFUSE_DATA`, exit 1.
Tested the domain separately. The local `type-param.c` calls the same
`domain` helper as `test/fronttool.c` with this complete input.

```text
family Box (A : Type 0) := box (unbox : A)
def wrapped : Box Nat := box Nat 42
def plain : Nat := unbox wrapped
def proof : Eq Nat plain 42 := refl
```

TinyCC compiled the fixture against base, lexer, parser, eval and check
from `src/front`. The assertion expected acceptance and printed
`domain Box Nat and projection = 42`, exit 0. For the indexed family in
the sample, `eval examples/inventory.lang lotCost` gave 250, exit 0,
using `makeLot 3 250`. Omitting the index gave `TYPE_ARITY`, exit 1,
in `index.lang`. The F15 result leaves general checked user families
and dependent lowering open.

## 8. Sigma projection and eta

`check examples/sigma.lang` printed `ok` and `eval examples/sigma.lang
offered` printed 1200, both exit 0. Use `witness` and `payload`.
`check dots.lang` on `s.1` gave `LEX_CHAR` for 0x2e. A binder
`fun (pack a b : Sigma ...) => a` in `pattern.lang` was parsed as
multiple binders and failed with `TYPE_MISMATCH`. Both exits were 1.
The eta assertion `Eq (Sigma (n : Nat) (Eq Nat n n))
(pack (witness s) (payload s)) s` with proof `refl` checked in
`eta.lang`, exit 0. The kit domain test also checks this case.

## 9. Equality

`check examples/equality.lang` printed `ok`, exit 0, including `Eq Nat
price cost`, `refl`, `symm`, `trans`, `transport P same u` and
`cong (fun (n : Nat) => natAdd n 1) same`. `check flag-eq.lang`
accepted `Eq Flag flagYes flagYes` and transport with a Flag family,
exit 0. The index is an explicit type argument of Eq. The motive P
must take the chosen index type. No separate Eq primitive per index.
This does not test computation of Cubical paths.

## 10. Axiom detection

There is no report flag. The check itself is the assertion.
`check examples/equality.lang` printed `ok` and exited 0.
`check test/check/axiom.lang` on `axiom magic : Nat` printed
`langc: REFUSE_AXIOM: magic: an axiom has no proof (rule R2)`, exit 1.

## JSPI

Measured for T3, E-3 and Q-S1-9. `/opt/homebrew/bin/node --version` gave
`v23.10.0`, as in [PIN](../PIN). The process reported
`/opt/homebrew/Cellar/node/23.10.0_1/bin/node v23.10.0 arm64`.
`/opt/homebrew/bin/deno --version` gave 2.9.8 aarch64 with
V8 15.0.245.2-rusty. `wat2wasm --version` gave 1.0.39.

Run `make probe-jspi`. The target assembles [jspi.wat](jspi.wat)
then runs the same [probe](jspi.mjs) in this order. Last arguments
specify the expected outcomes. No SDK is imported.

```text
/opt/homebrew/bin/wat2wasm probe/jspi.wat -o build/probe/jspi.wasm
/opt/homebrew/bin/node probe/jspi.mjs build/probe/jspi.wasm NoJspi
/opt/homebrew/bin/node --experimental-wasm-jspi probe/jspi.mjs build/probe/jspi.wasm Resumed
env DENO_NO_UPDATE_CHECK=1 /opt/homebrew/bin/deno run --no-config --no-lock --no-remote --cached-only --no-prompt --allow-read=build/probe/jspi.wasm probe/jspi.mjs build/probe/jspi.wasm Resumed
```

| Engine | typeof WebAssembly.Suspending | typeof WebAssembly.promising | Actual | Exit |
|---|---|---|---|---:|
| Node, default | undefined | undefined | NoJspi | 0 |
| Node, experimental flag accepted | function | function | Resumed | 0 |
| Deno, default V8 flags | function | function | Resumed | 0 |

Both resumed runs printed `entered suspended resolved resumed 42`.
The promising export received 40 and returned a promise before the
import resolved. The import waited for a local promise, added one,
then Wasm added one. Assertions check the order and result. No flag
refusal occurred. Exit 0 on the first run means the missing-feature
check worked. No module was entered.

Proposed launcher behavior is to test both functions before loading an
SDK, starting a session or sending a prompt. On absence emit `NoJspi`
with zero prompts. A rejected engine flag can prevent any launcher code
from running. Document the exact invocation for the pinned engine.
Embedding and Deno SDK compatibility still require S6 and S7.

## SQLite

Measured for T2 and R6 to R8. See [PIN](../PIN), the
[upstream archive](https://sqlite.org/2026/sqlite-amalgamation-3540100.zip)
and the [probe](sqlite-probe.c). I compared `PIN`, `probe/sqlite-probe.c`
and `Makefile` at errand-lang `8de8edd5ee4ea5e2f581be0a189ab23283ce5e56`.
The local cache supplied 2,990,966 bytes of upstream source. Its
`openssl dgst -sha3-256` result matched the reference pin.
The extracted C and header Git blobs matched that commit, respectively
`ac7549011639e3f1df0b6ef6faf85760a2d2292e` and
`30d431bc34ae21b25cb1906ca0b88cbb5d2b3ac2`.

Run `make probe-sqlite`. `verify-sqlite` checks that `vendor/$(SQLITE).zip`
is listed and runs `shasum -a 256 --strict -c vendor/SHA256SUMS`, which
must print `OK` before extraction under build. TinyCC compiles the 3.54.1
amalgamation with the following flags. The host C compiler checks
the test with warnings as errors. TinyCC links and runs it.

```text
-DSQLITE_THREADSAFE=0 -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_DQS=0
-DSQLITE_DEFAULT_MEMSTATUS=0 -DSQLITE_DISABLE_INTRINSIC
```

Expected one committed row, an isolated tentative change, rollback,
constraint failures and a failed open. From `probes-1.log`, exit 0.

```text
SQLite 3.54.1 build/probe/s1.wvFfJN/parley.db
commit close reopen key=48 core=42 type=Nat rows=1
writer=43 reader=42 short/text/foreign-key refused rollback reopen=42 rows=1
missing parent SQLITE_CANTOPEN=14
PROBE OK sqlite
```

The path changes on every run. The test creates a private directory,
accepts no path, compares the full joined row after close and reopen,
checks a separate reader, rejects a 47-byte key, a text key and deletion
of a referenced row, then verifies rollback on disk. It closes handles
and removes its own file and directory. The 48-byte values are fixtures.
[S3 storage](../docs/STORAGE.md) uses this same object. It serializes
SQLite calls, enables and verifies foreign keys on each writer, rejects
unknown versions and tests failure and rollback on disposable graphs.

## Definition hash

**Selection under Q-S1-10.** Use SHA-384 with all 48 bytes. The user
specified a speed and security criterion, without naming an algorithm,
platform, input distribution or bit target. I chose the following
comparison for immutable reference keys. The
[S3 retest](#checked-definitions-and-updates) uses resolved definitions.

**Assumption.** A collision between distinct definitions matters. I used
a target of roughly 128 bits against generic quantum collision search.
For a random function with an n-bit range description and sufficiently
many inputs, the query order is `2^(n/3)`. See
[Zhandry on quantum collisions](https://arxiv.org/abs/1312.1027).
That suggests at least 384 output bits. This is a model and a screening
rule. It cannot prove post-quantum security of a concrete implementation
or predict attack cost in seconds. [NIST's hash table](https://csrc.nist.gov/projects/hash-functions)
lists SHA-384 in SHA-2 with 192 bits of classical collision strength.
It uses no lattice construction.

The original two options, a single BN254 field element and SHA-256,
fall below that width. Extending the output of BLAKE3 alone gives no
additional security according to its
[security notes](https://github.com/BLAKE3-team/BLAKE3/blob/master/c/README.md#security-notes).
I compared the following non-lattice candidates available through the
same local digest interface. SHAKE256 was asked for 48 bytes.
[BLAKE2b](https://www.rfc-editor.org/rfc/rfc7693) used its full 64 bytes.

**Measured.** `make probe-hash` compiles [hash-speed.c](hash-speed.c)
with TinyCC and links local OpenSSL 4.1.0. Expect six digests, correct
widths, empty-input vectors and finite timings, exit 0. Three runs,
including the Make target, returned 0. The SHA-384 empty digest matched
`shasum -a 384 /dev/null`. Each of four equally weighted synthetic inputs
had 64, 384, 1792 or 7680 payload bytes and 1, 2, 4 or 8 full dependency
keys respectively. The width cost is intentional. Each sample warms up
64 times then times 4096 init, update and final operations. The order
rotates for 19 rounds. Each column gives the median of the per-round
four-shape averages in ns/key, lower is better.

| Digest | Bytes | Run 1 | Run 2 | Run 3 |
|---|---:|---:|---:|---:|
| SHA-384 | 48 | 1857.8 | 1864.6 | 1849.2 |
| SHA-512 | 64 | 1921.2 | 1923.9 | 1919.4 |
| SHA3-384 | 48 | 3956.2 | 3960.0 | 3937.1 |
| SHA3-512 | 64 | 5755.7 | 5716.4 | 5740.0 |
| BLAKE2b-512 | 64 | 3615.5 | 3625.1 | 3603.7 |
| SHAKE256 | 48 | 3040.3 | 3067.6 | 3032.7 |

SHA-384 led this mix in all three runs. For the smallest input SHA-512
led, for example 160.2 versus 178.0 ns in run 3. No universal speed
ranking follows. This measures digest computation only. S3 compares
canonical bytes on a key hit and rejects a mismatch. Version any
future encoding or digest change. The S1 logs are
`hash-1.log`, `hash-2.log` and `hash-3.log`. Timing is outside the gate.

### Checked definitions and updates

`make probe-db` builds [db-speed.c](db-speed.c) with TinyCC. Run
`build/probe/db-speed` twice more for three samples of the same work.
The probe builds private graphs from six examples, the labelled and
univalence cases in `test/s2` and the five declarations in
`test/s3/graph.lang`. It applies `change.lang` to the last graph.
One submitted check changes five keys, with four rehashes, one law
and four scalar budgets.

| Format 1 workload | Keys | Target occurrences | Total bytes | Smallest | Largest |
|---|---:|---:|---:|---:|---:|
| Checked definitions | 97 | 157 | 20958 | 42 | 1366 |
| Changed graph | 5 | 7 | 701 | 42 | 357 |

The probe rebuilds the lengths and references at each candidate width.
It first reproduces every SHA-384 key from the writer. Each of 19
rotated rounds warms up with eight passes and then measures at least
4096 keys. Timings include key substitution in dependency order and
the digest calls. Parsing, checking, framing and SQLite are outside
the timer. Columns give median process CPU nanoseconds per key, in run
order, on the [pinned host](../PIN) with OpenSSL 4.1.0.

| Candidate | Bytes | Definitions 1 / 2 / 3 | Update 1 / 2 / 3 |
|---|---:|---:|---:|
| SHA-384 | 48 | 402.3 / 406.9 / 400.6 | 261.2 / 244.4 / 257.1 |
| SHA-512 | 64 | 433.7 / 432.0 / 426.0 | 382.2 / 362.4 / 377.3 |
| SHA3-384 | 48 | 910.8 / 951.6 / 941.0 | 713.2 / 649.0 / 672.9 |
| SHA3-512 | 64 | 1300.4 / 1309.0 / 1373.8 | 915.1 / 887.6 / 925.4 |
| BLAKE2b-512 | 64 | 850.4 / 866.7 / 898.1 | 594.6 / 562.4 / 602.2 |
| SHAKE256 | 48 | 797.9 / 792.1 / 825.5 | 582.0 / 553.2 / 581.2 |

SHA-384 led both workloads on both clocks in these three runs. Its
elapsed medians were 599.1, 1380.0 and 449.1 ns/key on definitions
and 2456.6, 271.5 and 343.7 on updates. The earlier elapsed-only
measurements led with SHA-384 in three runs on definitions and all
four on updates. In the fourth definition run SHA-512 took 2518.3
against 3521.7 for SHA-384, with the latter's quartiles at 428.2 and
11157.5. This variation prompted the paired CPU measurements. Wall
time depends on scheduling. O2 retains the Q-S1-10 choice under the
stated assumptions. No timing threshold gates a build.

## Three SDKs

T4, B3 to B7. Checked 2026-12-13 using three separate web searches
for Antigravity ACP, Codex SDK and Pi Agent SDK. Official pages describe
the roles. Versioned packages below fix the JS interface checked. Reading
published declarations adds no TypeScript to the language or database.

### Evidence and limits

I used `curl -q -fsS --proto "=https"` with the npm registry. For each
package the registry path was its scoped name with the slash encoded
as `%2f` followed by `/latest`. I saved the manifest and its specific
`dist.tarball`. The linked tarballs fix the versions for repetition.
For each archive, `openssl dgst -sha512 -binary FILE | openssl base64 -A`
matched `dist.integrity` after its `sha512-` prefix. The downloads,
checks and local extraction exited 0. Inspect with `tar -xzf FILE -C DIR
--strip-components 1` into a fresh directory. Only the transport and
session probes used a provider process or SDK runtime. No installation
or package fetch occurs in the gate.

| Q-S1-13 (b) | Expected scope | Measured in a fresh empty directory | Exit | Prompts |
|---|---|---|---:|---:|
| ACP | Handshake, then only if permission and retry controls are verified | Handshake and close passed. Live blocked. | 0 | 0 |
| Codex | One minimal read-only turn, exact match, no tools | One completed, matched, zero errors and tools | 0 | 1 |
| Pi | Require a configured eligible model, zero tools and zero retries | Session constructed. No model available. Live blocked. | 0 | 0 |

The three exits refer to the tests that ran. The live allowance is
**closed**. Count at dispatch, with no automatic retry. The tests used
no workspace input and kept no reply transcript or credential in the
report. These are dated records of commands already run. Do not replay.
The local files include the test sources and the logs named below.
The Node test driver was `/opt/homebrew/bin/node --test` in an empty
temporary working directory with a minimal environment and an external
timeout. These tests are separate from the JSPI experiment.

### Antigravity ACP

**Documented.** [Google's ACP server](https://antigravity.google/docs/cli/acp/)
is the coding **agent** launched with `agy acp`. The fixed adapter is the
**client**. This is the opposite integration direction from hosting
another agent in [the IDE](https://antigravity.google/docs/ide/extensions/acp/).
The npm [ACP SDK 2.15.0](https://registry.npmjs.org/@agentclientprotocol/sdk/-/sdk-2.15.0.tgz)
has no declared Node floor. The v1 JS client needs streams, JSON-RPC
over stdio and a compatible zod peer (used 4.3.6). It also needs the
executable and an authorized account for real turns. See
`dist/v1/stable/bindings.d.ts`, `dist/v1/schema/types.gen.d.ts`
2529 to 2550, 2639 to 2664 and 3111 onward, and `dist/core/jsonrpc.d.ts`.

1. Spawn the agent. Register `session/update` and
   `session/request_permission` on `new ClientApp()`. Connect it with
   `ndJsonStream(Writable.toWeb(child.stdin), Readable.toWeb(child.stdout),
   {maxMessageBytes})`. Send `cx.agent.request("initialize", ...)` with
   version 1 and only supported client capabilities. Then request
   `session/new` with an absolute cwd and an empty MCP list.
2. For a [prompt turn](https://agentclientprotocol.com/protocol/v1/prompt-turn)
   request `session/prompt` with `{sessionId, prompt:[{type:"text", text}]}`.
   The response has `stopReason` and optional metadata. It has no final
   text field. Gather text blocks of `agent_message_chunk` in order for
   this session and turn. Keep thought and user chunks out. Expose
   bounded tool_call and tool_call_update notices. A `usage_update`
   reports used context, context size and possibly cumulative cost.
   Leave per-turn token counts absent. Exact final-message boundaries
   and chunk behavior in this agent still need a fixture.
3. Reuse the session ID serially. Negotiate load and close before use.
   `session/cancel` is a notification for the turn. An RPC
   `cancellationSignal` can issue `$/cancel_request`. With
   `stopWaitingOnCancel` the client can reject immediately. Check for
   prior abort before sending. Cancellation and an RPC deadline do not
   guarantee that a remote action has stopped. Bound cleanup separately.
4. Proposed stop mapping is `end_turn` to completion, `max_tokens` to
   `Over`, `max_turn_requests` to `Limited`, `refusal` to `Refused` and
   `cancelled` to `Cancelled`. Handle RequestError -32800 as cancellation,
   -32002 for a missing session as a session fault, transport EOF and
   invalid frames as closed failures. Do not expose raw RPC errors.

**Measured.** `/opt/homebrew/bin/agy --version` reported 1.5.14.
`timeout -k 5 40 /opt/homebrew/bin/node --test acp.test.mjs` ran
`agy acp --sandbox --disable-telemetry --include-default-customizations=false`
with no client tools or MCP servers. The permission handler cancelled
requests. There was no prompt method in the test. `acp-handshake.log`
recorded exit 0 and the following output.

```text
protocol 1 load true close true
session true modes [ 'default', 'accept-edits', 'auto', 'plan' ] total 4 retry control false
closed
attempts=0
```

**Blocked.** None of the mode names proves confinement to ReadOnly or
WorkspaceWrite. A cancelled permission request cannot control actions
approved elsewhere. The [terminal sandbox](https://antigravity.google/docs/sandbox/)
alone does not establish the full session policy. No advertised config
option ID matched the retry check. This does not establish that a
control is impossible. Require verified containment and retry control
before dispatch. No live conclusion on final text, usage, deadlines or
cancellation.

### Codex

**Documented.** The [OpenAI SDK guide](https://github.com/openai/codex/blob/main/sdk/typescript/README.md)
and [SDK 0.177.4 archive](https://registry.npmjs.org/@openai/codex-sdk/-/codex-sdk-0.177.4.tgz)
describe a Node client driving a Codex CLI child. The package requires
Node >=18. Check `dist/index.d.ts` 172 to 243 and 256 to 336 and
`dist/index.js` 55 to 120, 170 to 235 and 396 to 397. A compatible binary and
provider authorization are separate requirements.

- Construct `new Codex({codexPathOverride, env, config})`. Use
  `startThread({workingDirectory, sandboxMode, approvalPolicy:"never",
  webSearchMode:"disabled", networkAccessEnabled:false})`. Restrict
  sandbox modes to `read-only` and `workspace-write`. Refuse full access,
  extra writable roots and unverified overrides. Verify effective
  confinement before allowing writes. The sandbox network setting
  concerns the worker. The provider itself needs connectivity.
- `await thread.run(input,{signal})` returns completed items, finalResponse
  and nullable usage. The SDK takes the last completed agent_message
  text. `await thread.runStreamed(input,{signal})` returns an object
  whose events field is an async generator. Expect thread.started with
  the ID, turn.started, item.started, item.updated, item.completed and
  turn.completed. Command, file and MCP items can supply tool notices.
  Item updates can be snapshots. Never append them as presumed deltas.
- Turn usage has input_tokens, cached_input_tokens,
  cache_write_input_tokens, output_tokens and reasoning_output_tokens.
  This release defaults a missing cache_write_input_tokens to zero in
  its parser. Preserve the provider's accounting semantics. Do not add
  cached or reasoning subsets to totals. Reuse a thread serially, or
  `resumeThread(id)` when persistence is available. The S1 ephemeral
  test did not exercise resume.
- A per-turn AbortSignal reaches the spawned process. Impose a host
  deadline and a cleanup timer. A stream can report error or turn.failed.
  Startup, JSON parsing, nonzero exit, signal termination and the buffered
  run can also throw. Catch and sanitize all paths. Bound stderr and line
  buffering outside the SDK if necessary. Configure both request and
  stream retries using the [configuration reference](https://learn.chatgpt.com/docs/config-file/config-reference).

**Measured.** `codex --version` gave 0.177.4. The login status check
exited 0 with output withheld. The construction check exited 0. For
the single Q-S1-13 attempt, the driver used
`timeout -k 5 65 /opt/homebrew/bin/node --test codex.test.mjs` with its
one-time opt-in. A TinyCC launcher verified the empty cwd and read-only
mode and added `--ephemeral` and `--ignore-user-config`. Project context,
shell, search, apps and memories were disabled. Both retry settings
were zero. An exclusive `codex.attempt` marker preceded `runStreamed`.
The abort timer was 45 s. The fixed, non-workspace test requested only
an acknowledgment. `codex-live.log` recorded exit 0.

```text
ReadOnly fresh=true request_max_retries=0 stream_max_retries=0
attempts=1
turns: 1, completed: 1, tools: 0, errors: 0, matched: true
input: 11118, output: 5, cached: 0
```

These are SDK counters including provider overhead. One submitted turn
does not give a price or measure internal inference calls. Untested
items include cancellation, resumable dialogs, WorkspaceWrite, tool
notices, fault mapping and use under Deno.

### Pi

**Documented.** The [Pi SDK guide](https://docs.pi.dev/latest/sdk)
and [coding-agent 1.10.0 archive](https://registry.npmjs.org/@earendil-works/pi-coding-agent/-/pi-coding-agent-1.10.0.tgz)
identify `@earendil-works/pi-coding-agent`, Node >=22.19.0. See
`dist/core/sdk.d.ts`, `dist/core/sdk.js` and
`dist/core/agent-session.d.ts` 403 to 420, 594, 706 and 975.
The installed SDK factory and registry factory had equal SHA-256 values.

- `await createAgentSession({cwd, modelRuntime, model, sessionManager,
  settingsManager, resourceLoader, tools, noTools})` yields an object
  including `session`. Select a configured model explicitly. For isolated
  turns use `SessionManager.inMemory(cwd)`. Reuse the same session for
  a dialog, one pending prompt at a time. The default discovery and
  session settings can load context and persist data. Supply explicit
  settings, loader and manager.
- `session.subscribe(listener)` returns an unsubscribe function.
  `await session.prompt(text)` resolves to void on completion. Observe
  message_update with `assistantMessageEvent.type == "text_delta"`,
  tool_execution_start, tool_execution_update, tool_execution_end,
  message_end, turn_end and agent_end. Check the latest assistant for
  this turn, including stopReason, before using
  `session.getLastAssistantText()`. It can be undefined. Never return
  a previous answer on failure. Assistant usage includes input, output,
  cacheRead and cacheWrite. Aggregate each completed assistant message
  once where the run has well-defined totals.
- Use `session.abort()` on a deadline, wait a bounded time, unsubscribe
  and `session.dispose()`. Catch prompt rejection and check for error,
  aborted or length stops even if the promise resolves. Handle missing
  model, unavailable authorization, provider limits, tool errors and a
  busy session. Disable automatic retries at both levels and disable
  extra model work such as compaction when enforcing a cap.
- Tool selection is the permission surface. There is no verified general
  WorkspaceWrite sandbox in this session API. Start with `noTools:"all"`
  and `tools:[]`, no injected extensions, context or MCP. Any permitted
  tools need independently enforced path and process boundaries.

**Measured.** `timeout -k 5 55 /opt/homebrew/bin/node --test pi.test.mjs`
constructed the session with an in-memory manager, model discovery over
the network disabled, no history, no cache warming, a 25 s provider
timeout and no retries. `pi-session.log` recorded exit 0.

```text
built-in available count 0 eligible count 0
ReadOnly tools=0 retry=0 providerRetry=0 contextFiles=0 history=0 openai gpt-5.4-mini
Unavailable: no configured built-in test model, attempts=0
```

**Blocked.** The model name is a construction fixture only. No eligible
model was available under these settings. No prompt or retry was sent.
A configured, authorized model and fresh user approval are needed for
a live check of events, usage, faults or cancellation.

### Consequences for B3 to B7

The following is a proposed mapping from the measured and documented
interfaces. It requires mock tests. It does not report observed failures
for all three providers.

| Group | Adapter obligation | Evidence still needed |
|---|---|---|
| B3 | Preserve final text separately from stream notices. Decode to a checked cell with a sum. Mark unknown usage fields absent. | Multi-message final boundaries, cached accounting and decode vectors |
| B4 | Agent selects one of the three providers and an explicit mode. Reject before sending when the mode cannot be enforced. | WorkspaceWrite containment, especially ACP and Pi. No bypass through tools or configuration. |
| B5 | `Unavailable` for missing provider or model, `Denied` for auth or policy, `Limited` for rate or provider request limits, `Refused` for explicit refusal, `Over` for size or incomplete length, `Cancelled` or `TimedOut` according to the first stop cause, `Broken Reason` for malformed transport, session loss or process failure | Inject each category per adapter. Do not infer a refusal by matching ordinary reply text. Unknown errors stay bounded and redacted. |
| B6 | Reserve a slot before dispatch. Enforce deadlines, queue limits, one terminal result and bounded cleanup. Normalize ordered text delta, replacement snapshot and tool metadata only when supported. | Stop races, stale callbacks, backpressure, stderr and memory limits. No promise of token-level streaming from every SDK. |
| B7 | Scope one session to one fueled dialog, serialize turns, reset turn collectors, close or dispose on exit. | Two-turn fixtures, isolation, loss, late events, abort and zero-fuel checks |

A cooperative cancel cannot revoke external writes. Provider promises
alone cannot give a hard process deadline. The launcher needs supervision
and a finite local cutoff. Keep usage, billing and internal tool counts
separate from the checked bound on outbound prompts.

## Consequences for M0

Keep the kit compatibility tests and exercise E-1 and E-2 before adding
effects. Preserve the host refusals until checked replacements exist
(sections 3, 4 and 7). Use the offline probes to guard T2 and T3. The
single-module launcher must still prove its preflight and event behavior
on both engines. Resolve the open items in [SPEC section 9](../SPEC.md#9-open-items)
before claiming provider parity or end-to-end safety.
