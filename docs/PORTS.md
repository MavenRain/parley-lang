# Four bounded prompt workflows

Run `make check-ports` from the repository root with [the pinned tools](../PIN).
It also runs in `make check`. The tests use synthetic replies on virtual
clocks. They need no accounts, provider SDKs, original workflows or
network access.

The [survey](CORPUS.md#ranked-s10-ports) selected four prompt portions.
A host prepares files, resolves lines and supplies any HTTP results in
errand-lang. Here a short token stands for each prepared input. No
repository contents, credentials, URLs or original prompt bodies enter a
request. All four programs check the role roster and the required inputs
before asking. A missing roster gives `NoRole`. Missing data gives
`NoHTTP` for audit and `NoFile` for the others. These are handled exits
with zero attempts. A launcher can separately refuse unavailable capacity,
a hidden retry, an extra prompt or an insufficient deadline at preflight.

## Run a fixture

Run the commands separately. Use a fresh output name under `build`.
The source mock prints an Exit. The scanned launcher prints the payload
alone on stdout and its budget on stderr.

```sh
build/langc fmt --check examples/ports/audit.lang
build/langc check examples/ports/audit.lang
build/langc check --json examples/ports/audit.lang
build/langc bounds examples/ports/audit.lang audit
build/langc mock examples/ports/audit.lang audit test/s10/audit.world audit http
build/langc build examples/ports/audit.lang --entry audit -o build/port-audit.mjs
build/langc scan examples/ports/audit.lang audit build/port-audit.mjs
node --experimental-wasm-jspi build/port-audit.mjs --mock test/s10/audit.world audit http
```

Expect `B-superseded` and `P=7 W=20111ms`. The arguments stand for
a fixed local roster and prepared data. The roster is a single token
per workflow. A partial roster fails the check. These tokens neither
look up real roles nor grant capabilities.

```sh
build/langc mock examples/ports/sections.lang sections test/s10/sections.world SV 15 16
build/langc mock examples/ports/sections.lang frontEight test/s10/sections.world
build/langc mock examples/ports/sections.lang backEight test/s10/sections.world
build/langc mock examples/ports/panel.lang panel test/s10/panel.world GLSJ build
build/langc mock examples/ports/context.lang context test/s10/context.world FVE shards
```

## Reading the budgets

All times below are virtual milliseconds. A turn has a 10 ms deadline,
1 ms cleanup and a 32-byte reply cap. A result at the deadline loses
to expiry. There is no implicit retry. The survey allows 11 ms of
waiting per possible call. P counts possible starts. W also pays for
local work, launch, shutdown, arguments, setup, terminals and notices.

| Work | Survey calls / wait | P per invocation | W per invocation | Invocations |
|---|---:|---:|---:|---:|
| Audit | 10 / 110 | 7 | 20111 | 1 |
| Sections, source Tasks | 96 / 1056 | 48 | 20626 | 2 |
| Sections, executable Entry | 96 / 1056 | 12 | 20167 | 8 |
| Review panel | 4 / 44 | 4 | 20072 | 1 |
| Context | 4 / 44 | 4 | 20072 | 1 |

For these limits the [static rule](TASK.md#static-bounds) gives
`W = 20002 + maxArgs * (maxBytes + 1) + 13 * P + maxEvents`.
Each execution reserves 20000 for local work and one each for launch
and shutdown. In the JSPI mock the checked charge is settlement plus
two, one per argument and argument byte, two per start, one per event
and the verified instruction visits divided by 1000, rounded up.
The charge includes a conservative local bound. It is separate from
physical elapsed time and from the survey's wait allowance.

| Schedule | Output | Starts | Finish | Settled | Charged |
|---|---|---:|---:|---:|---:|
| Contested audit | B-superseded | 5 | 8 | 8 | 211 |
| Separate keys | unopposed | 3 | 5 | 5 | 204 |
| Discovery expires | TimedOut | 1 | 10 | 11 | 206 |
| Panel C, A, B | fix | 4 | 6 | 6 | 105 |
| Empty panel | blocked-verify | 3 | 4 | 4 | 101 |
| Duplicate finding | 0 | 4 | 7 | 7 | 12545 |
| Dismissed at verification | 0 | 3 | 5 | 5 | 12541 |

## What each port checks

### 1. [Audit, rule and verify](../examples/ports/audit.lang)

Discovery at 1 assigns A and B a common key. B finishes at 3 and A
at 5. A fold indexes the reports by member and compares keys. With
both present the clerk sees the two opinions in member order, awards
A at 6 and verifies B at 8. The single disposition is B-superseded.
Reversing the completion order leaves the question and result intact.
Separate keys or just one remaining report give no ruling. Equal
opinions on a shared key still go to the clerk. A corrected disposition
takes precedence over the ruling.

The survey allows two attempts at each of five sites. In the inspected
helper only the two reviews have a second tier. Each can try it once
on null or a thrown call, represented here by a transport fault.
Discovery, ruling and verification run at most once each. Hence the
tighter seven calls and 77 ms wait. Missing local roles fail before
discovery. The reserve role is explicit in the full roster.

### 2. [Section pipeline](../examples/ports/sections.lang)

A fold allows two additional tries on an empty answer at either stage.
A fault stops that section. Only a scout returning its section's own
candidate enables verification. The IDs are distinct, from 01 to 16.
The first 14 scouts finish at 1 and their verifiers at 3. Section 15
gets an empty result at 2, a candidate at 4 and a shipment at 6.
Section 16 gets three empty results at 1, 3 and 5. It has no verification.
That gives 28 + 3 + 3 = 34 starts, 15 shipped, zero held and one drop.

**Why split.** Sixteen pipelines times two stages times three attempts
gives 96 possible calls. The C driver appends
[`unsplit.part`](../test/s10/unsplit.part) to the same source. The
resulting `allSections` Entry fails with `TASK_BOUND`, before building
or storing anything. The language maximum remains 64 per Entry.

* The closed source Tasks `frontEight` and `backEight` return two typed
  lists of eight outcomes. They assume a complete fixed roster. Together
  their static P is 96 and W is 41252, including two local allowances.
* The executable uses eight invocations of `sections` with `SV` and two
  IDs at a time. A pair has just 16 possible success strings, so a
  fixed table preserves both positions without building runtime text.
  S means shipped, H held, D no scout and V no verdict. A fault is
  a handled failure. The last pair prints `SD`. Join the pairs in
  section order. Eight launches reserve `8 * (20002 + 9 + 12 * 13)`
  or 161336 ms. The 1056 ms wait cap is part of this total.

| Round | Starts | Sum of turn waits | Shared finish / settled | Serial finish / settled | Serial charge |
|---|---:|---:|---:|---:|---:|
| Ranked | 34 | 53 | 6 / 6 | 27 / 27 | 1567 |
| Reversed ties | 34 | 53 | 6 / 6 | 27 / 27 | 1567 |
| Two empty replies before every success | 96 | 864 | 54 / 54 | 432 / 432 | 2096 |
| Every scout expires | 16 | 176 | 10 / 11 | 80 / 88 | 1592 |

The tests compare the original round with the union of group traces
measured from each group's own start. They check IDs, questions,
replies, attempt order within a section, skips and outcomes. In the
expiry case each turn needs one millisecond of cleanup. Two concurrent
expiries settle in 11 ms but cost 22 ms of summed wait.

**Timing counterexample.** Two independent groups suffice. Give A a
single 3 ms call and B a 1 ms call. Starting together yields B at 1
then A at 3. Starting B after A yields A at 3 then B at 4, even before
counting extra setup. Serial execution changes global completion order
and elapsed time. In the ranked round a shared start puts the first
empty reply from section 16 at 1, before section 01 ships at 3. With
serial pairs it arrives at 22. A single 96-call Entry and preservation
of the original global clock remain blocked.

**Competing faults.** Two scouts also suffice to distinguish fault
selection. Let 01 time out at 10 and deny 03 at 1. The isolated
JavaScript pipeline uses `Promise.all` and reports the first rejection,
`Denied`, in either input order. The Parley pair waits for both, then
selects the first failure in input order. In a separate check the
source, Node and Deno returned `TimedOut` for 01, 03 and `Denied`
for 03, 01. The same issue arises across groups if 01 and 02 expire
and 03 and 04 are denied. The first failed group in input order need
not contain the earliest rejection. A bounded fold over final values
has no arrival times. The four ranked rounds never require choosing
between different concurrent faults. Use this split only for independent
work without a cross-group race, shared session or first-error contract.

### 3. [Panel review](../examples/ports/panel.lang)

Only the review phase runs. The build is an inert token. C settles at 1,
A at 3 and B at 4. The join uses the gate, logic and scan positions A,
B and C in input order. One adjudication returns `fix` at 6. The tests
also cover all six completion orders, a tie and missing positions.
With both gate and logic absent the run returns `blocked-verify` even
if the scan has data. No adjudication runs. A missing decision after a
valid panel gives `blocked-judge`. No build or editing phase runs.

### 4. [Context review](../examples/ports/context.lang)

Two precomputed, pinned shards supply at most one hit each. No scout,
tripwire or fallback runs. Right returns a high finding at 1 and left
a medium finding at 3. A fold groups by file and line. Both refer to
file a, line 7. The higher severity wins and the other title stays in the
verification prompt. One key reaches the verifier, which upholds it at
5. The critic rejects the only survivor at 7. Zero remain. Reversing
arrival order gives the same prompt and count.

The distinct case uses a medium hit in file a and a high hit in file b.
There is one verification batch with a common verdict and at most one
eligible critic target. Dismissed hits do not survive. Medium or
downgraded hits can survive without escalation. With no eligible
survivor the trace has no critic call.

## Independent controls and limits

The ranked paths need neither shared sessions nor a first-result race.
[Controls](../examples/ports/controls.lang) check them separately.

| Entry | P | W | Observation |
|---|---:|---:|---|
| follow | 2 | 20028 | A gets B, which becomes the second prompt in the same private session. The reply is C. Loss of session stays a fault. |
| exhaust | 1 | 20015 | One turn returns B. Fuel prevents a further step or request. |
| race | 2 | 20028 | The winner at 2 returns B. The loser due at 9 is cancelled by 3. Late publication and repeated cancellation have no effect. An earlier fault can win. |
| stream | 1 | 20018 | Two deltas form AB. Denial at 3 gives `AB:Denied`. A later success is ignored. A snapshot replaces an invalid prefix. |

The collector folds over a finite alphabet. One open Text input to
`decode Token` already gives `REFUSE_RESIDUAL` in
[`open-codec.lang`](../test/s10/open-codec.lang). Use finite reply tags
for these fixtures. A general decoder applied to runtime text remains
outside the supported workflow target.

A small [comparison case](../test/s10/compare.lang) folds over up to
six arguments and compares each with `"水"`. Across lengths zero to
six that gives 21 comparisons. Reserving 65536 iterations for every
comparison exceeded 20 million visits. The [compiler](WORKFLOW.md)
can use the known operand's byte length (three here) when the full
bound fails. Both operand orders and the empty literal are tested. The
[two-open-operand case](../test/s10/dynamic.lang) still fails with
`WASM_RESERVE`. No primitive, new format or higher limit was needed.

## What the comparison establishes

[Vectors](../test/s10/vectors.mjs) pin values, classifications, starts
and finish times before execution. [The reference](../test/s10/reference.mjs)
models the original decisions using JavaScript objects, promises and
a private clock. It imports no compiler, runner or Parley values.
Turn offsets are relative to dispatch. Occurrence IDs break time ties.
[The host tests](../test/s10/workflow.mjs) finish the reference before
loading any image. They compare source results, actual question and
model bytes, terminal values or faults, dispatch and delivery times,
unused branches, budget reports, process exits and both output streams
on Node and Deno.

For S10 an independent local comparison also ran selected statements
from the originals with synthetic objects, mock calls, parallel joins
and a two-stage pipeline. It matched 63 cases with 398 starts on each
engine. Another 24 cases checked the local preflight boundary and made
no original calls. The table identifies the read-only sources. Line
ranges are inclusive and refer to the recorded versions.

| Original | Inspected control flow | SHA-256 |
|---|---|---|
| `audit-rule-verify.js` | 108 to 152, 156 to 251 | `327db94f02b2c661f1272599f507515c227c8aa62135bbe654d7cda46fa14993` |
| `orbgrand-round.js` | 33 to 102, 151 to 184, 231 to 252 | `a6daa4f94d71c9ee62c7868135abfce255566c07ffb67553cf399c93d907d345` |
| `topcoat-oracle-m24-build.js` | 239 to 264, review at 243 to 261 | `66bd00b51ba3355cea8f6bebeb62bf3f2ee2d73104f5cd6803731c352cdc1d03` |
| `ctxcat-review.js` | 67 to 68, 173, 429 to 452, 1025 to 1058, 1188 to 1300 | `8d7837aacecbf89ec21a480c43096d5900d44b41e7847306bf0fea0cff5acedb` |

The local comparison substitutes small records for external schemas,
null for the empty answer and explicit errors for denied, malformed,
expired and thrown calls. It drains started work. Finish in the tables
is the last terminal consumed, and settlement also includes cleanup.
These assumptions do not establish how a real provider or a scheduler
with different concurrency limits handles exceptions. The original
programs, extracted statements and local paths are outside the
portable gate.
