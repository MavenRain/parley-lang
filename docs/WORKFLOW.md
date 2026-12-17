# One workflow executable

A checked `Entry` compiles to one JavaScript module with Wasm, a
resource manifest and a fixed launcher. The default and mock paths
need no SDK, network, provider account or sidecar file. The mock
world is input. The worker loads the same executable. S7 adds
[provider turns](PROVIDERS.md) behind a separate, explicit cap.

## Build, inspect and run

Run these commands separately at the repository root after `make build`.
Use a fresh output path. A module with just one Entry may omit
`--entry NAME`.

```text
build/langc check test/s6/workflows.lang
build/langc bounds test/s6/workflows.lang lRace
build/langc build test/s6/workflows.lang --entry lRace -o build/lRace.mjs
build/langc scan test/s6/workflows.lang lRace build/lRace.mjs
node --experimental-wasm-jspi build/lRace.mjs --mock test/s5/tie.world
env DENO_NO_UPDATE_CHECK=1 deno run --no-config --no-lock --no-remote --cached-only --no-prompt --allow-read=build/lRace.mjs,test/s5/tie.world build/lRace.mjs --mock test/s5/tie.world
```

Both runs write `P=3 W=20059ms` and a newline to stderr before the
first simulated prompt. They write `Denied` to stdout and return 1.
The race selects the same occurrence as the
[source oracle](TASK.md). The entry itself handles the fault.

```text
build/langc build test/s5/entry.lang --entry each -o build/each.mjs
node --experimental-wasm-jspi build/each.mjs --mock test/s5/two-inputs.world go go
```

This one writes `P=2 W=20050ms` to stderr, writes `complete` to stdout
and returns 0. The default schedule is empty. Pass
`--` as the first option to treat the rest as arguments. Inputs are
the strings supplied by the engine. Reject unpaired surrogates and
check each encoded byte count before execution.

| Process result | Meaning |
|---|---|
| 0 | Exit Success |
| 1 | Exit HandledFailure |
| 2 | Startup or input refusal, such as NoJspi, InputLimit or MockWorld |
| 3 | Supervised expiry, adapter or record failure, or output failure |

An Exit carries arbitrary valid Text. The launcher adds no newline or
diagnostic to stdout. A declared turn without a terminal by its
deadline supplies the typed fault `TimedOut`. A missing assignment
is an invalid world. A missing engine feature prevents execution.
Neither case fabricates a program result.

### Trust and inspection

[The packager](../src/bundle.c) creates a new file exclusively after
the independent reader accepts the module. The compiler embeds the
[fixed host](../runtime/runner.mjs) at build time. No source fragment
is interpolated into JavaScript. A SHA-384 digest detects changed
module bytes. This is an integrity check inside a trusted artifact.
It cannot authenticate a replaced script.

S7 starts the file with a fixed Node interpreter line and publishes
it with owner-only permissions (0700). The Codex SDK can then execute
the same file as a bounded relay. The byte scanner checks this line
and both constants. Rebuild older artifacts with the matching compiler
to use the new launcher. The Wasm ABI and storage format remain at 1.

Use `langc scan FILE NAME SCRIPT` before running an artifact you need
to verify. This command executes no JavaScript. It checks the source,
named Entry, exact launcher, digest, canonical base64 and decoded bytes
including all immediates, guards and section lengths. With `--bytes`
it writes only the checked binary to stdout. The gate uses this mode
to check the actual bytes with WABT, then removes the extraction.

Only the named point definitions of types Agent, Prompt, Event and
Result Reply Fault from the checked program can serve as schedule
values. The dictionary contains their names and data, including
unused eligible points when P is positive. Text is hex encoded. Exact
unsigned counts are decimal strings. Missing counts are null. Treat
the entire source and all generated files as visible. Do not put
secrets in the source. No environment credentials, runtime arguments
or world files are copied into the executable.

## Checked entry and control

[Lowering](../src/flow.c) starts with the same `TaskBudget` used by
`bounds` and [storage](STORAGE.md). Admission and affected updates
rebuild the target obligations. The entry specializes on every list
length from zero to its declared maximum. Each specialization receives
fresh unknown Text values. Only the selected length executes. A local
holds each saved result, watch state, remaining notice count, lease,
discriminant or continuation input. Zero denotes a pending result.
A nonzero address denotes a value.

One Wasm function runs the control loop. A pass starts all ready work,
including both branches of a join or race. A pass with a delivery may
consume just that record. It propagates a completion through its live
ancestors and starts any newly ready continuation before waiting
again. A join preserves argument order. A race closes pending losers
in its scope. A completed root returns the Exit address. Each schedule
iteration consumes a notice or a terminal, except for the initial
pass. The limit is `events + P + 1`. A separate counted byte loop
compares UTF-8. There are no Wasm helper calls or recursive activations.

A [dialog](DIALOG.md) has one start site, a remaining fuel counter,
a guarded state and at most one active lease. The same pass can start
its next turn after receiving a terminal success and computing a
continuing step. The observer seed and notice counter reset at start.
The target charges the transition at most n minus one times, the
terminal handler n times and the event handler n times the notice cap
for positive fuel n. Zero fuel reduces before lowering.

The target specializes pure computation and proofs in the checked
normalizer. It retains point fields, indices that carry data, projections,
branch tests, exact Nat equality and order, Text length and bytewise
comparison. It visits every reachable open arm. A supported constructor
has a fixed layout and its eliminator binds the same fields. Runtime
closures, open recursive motives, unresolved path computation, open
decoders and arithmetic without a lowering proof cause
`REFUSE_RESIDUAL`. Pure ties use the source structural order when
provable. An unresolved tie is refused. A discarded field that reduces
away before lowering introduces no runtime demand. The scalar verifier
and its proof and demand checks remain separate.

Byte comparison visits at most the shorter UTF-8 length. The compiler
first verifies the usual full byte limit to keep existing images
identical. If verification fails, it can lower the loop limit for a
known Text operand to its byte length and run the full verifier again.
For an empty literal the loop limit is one and the preceding guard
skips the loop. Two open operands keep the full limit. The visit ceiling
and byte reader are unchanged. See the [port cases](PORTS.md).

The target can fold a completed list of replies or summaries. It
bounds the number of links by the charged constructor sites and uses
counted loops with private scratch space for the right fold. A traversal
in a recurring observer or a traversal of a growing accumulator without
an independent length bound gives `REFUSE_RESIDUAL`.

[Verification](../src/flow_verify.c) checks local numbers, structured
control, counter initialization and preservation, and a conservative
bound on visits. It adds both arms and multiplies by all enclosing
loop limits. The encoder and reader recheck these measurements.
[The encoder](../src/wasm.c) emits unsigned range guards before memory
operations and cursor arithmetic. An invalid host result returns a
boundary error. The [reader](../src/scan.c) accepts only that grammar.
There is no start section, table, indirect call, memory growth,
`unreachable` or trapping division or conversion. The only exports
are `memory` and `run () -> i32`. A latch makes the instance single use,
even during a suspension.

## ABI 1

The `parley.workflow` custom section is canonical UTF-8 JSON. The
launcher checks the exact fields, dictionary, bounds, entry, ABI,
module imports and exports, fixed memory size and immutable turn
descriptors. Only a checked image can create a run. All word offsets
below are in bytes. Integers in memory are little endian. Every pointer
is an unsigned absolute byte address.

| Region | Meaning |
|---|---|
| 0, 4 | Single-use latch and actual argument count |
| 8 to 519 | Up to 64 Text pairs, each a byte length followed by a pointer |
| 520 to size | Constants and descriptors in the active data segment |
| size to heap | Reserved input bytes and alignment padding |
| heap to heap + arena | Monotone storage for constructed values and deliveries |

Upper limits in the last three rows are exclusive. A cell has its
zero-based constructor tag followed by one u32 pointer per data field.
Products use tag zero. Built-in options use 0 for none and 1 for some.
Result uses 0 for Ok and 1 for Err. A Nat is an exact u64. Text has
a length and byte pointer, with no terminator. The boundary list is
the counted argument vector. Known list spines specialize in the
compiler. Exit has tag zero, an output Text pointer and a status
pointer to tag 0 or 1.

A descriptor is seven u32 words. The first packs version, provider
ordinal and permission ordinal in the low three bytes. Version 1 has
a zero high byte and starts one fresh turn. Version 2 uses the high
byte for a serial cap from 2 through 64. This extends the descriptor
table within ABI 1. The same imports and record tags apply. An older
launcher refuses version 2. A manifest with serial sites must also
carry `sessionBytes = P * 65536 + replyBytes`. The verifier and launcher
cross-check sites, caps, modes, model strings and reservations.
Next come the model Text pointer and five Limits fields
in declaration order. A prompt points at a tag-zero cell with one
Text pointer. Default and `--mock` runs simulate both modes with no
write capability. A `--live` turn enforces its mode as described in
[PROVIDERS](PROVIDERS.md#supported-modes).

| Private import in parley | Inputs | Result |
|---|---|---|
| start | descriptor, 28, prompt | Fresh lease |
| wait | none | Twice the ready lease plus 1 for a terminal or 0 for a notice |
| read | lease, destination, capacity | 1 for notice, 2 for terminal |
| cancel | lease | 0 for a closed loser |

All parameters and results are i32. A bad import returns -1. The host
binds each copy to the exact offer and live owner. A lease is
`generation * 256 + slot`, with both components in 1 through 64.
A slot retires before reuse. At most P starts rule out wraparound.
A second cancel of an already cancelled lease is harmless. A stale
callback cannot publish into a replacement. Only wait uses
`WebAssembly.Suspending`. The host enters once via
`WebAssembly.promising`. It catches throws, consumes rejections,
and never calls back into Wasm from an import.

### Delivery layout

A delivery reserves 160 bytes plus the advertised payload cap,
including when the cap is zero. Count and terminal reservations are
independent. These offsets are relative to the destination. Pointer
values in the record include that destination.

| Offsets | Meaning |
|---|---|
| 0, 4, 8, 12 | Version 1, delivery kind, lease, payload length |
| 16, 20 | Event or Result tag and pointer to 24 |
| 24, 28 | Delta or Snapshot Text pair |
| 24, 28, 32, 36, 40 | Tool pair tag, two pointers, Kind and Phase tags |
| 24, 28, 32 | Fault tag, then only for Broken a pointer and Reason tag |
| 24, 28, 32 | Reply tag, Text pointer to 36, Usage pointer to 44 |
| 36, 40, 44, 48 through 64 | Reply Text pair, Usage tag and five option pointers |
| 68 + 16i | Option tag, pointer to its own u64, exact count for field i |
| 160 onward | Text bytes or the two Tool tags, within the payload cap |

Usage fields follow the checked declaration order. Missing means all
three option fields are zero. A measured zero has a present tag, a
valid pointer and an actual zero. All unused header words are zero.
The host validates offsets, lengths, tags, UTF-8 and integer ranges
before handing off a record. The module checks the envelope again.
Overflow consumes the reserved terminal as `Over`, without exposing
a partial payload. A successful reply provides its own final Text.
Deltas append to a private preview. Snapshots replace it. Tool reports
contain no arguments. Late events and terminals are ignored.

The host checks the entire [world](TASK.md) before execution. Each
actual request takes the first unused matching declaration. Equal
requests keep distinct logical occurrences. At a swap the world must
carry the assignments with those occurrences. Choose the next eligible
record by virtual time and then ID. A zero-offset continuation becomes
eligible after its predecessor. Deadline ties time out. An adapter
throw or rejection produces `Broken Transport` while the slot is live.
Closing a loser, expiry or overflow charges at most its cleanup limit.
Cancellation never implies remote rollback.

## Resource limits and O7

| Resource | Supported maximum |
|---|---|
| Input | 64 arguments of 65536 UTF-8 bytes each |
| World | 1 MiB, 8192 rows, 64 declared occurrences |
| Prompts and simultaneous slots | P, at most 64, including losers |
| Turn | 4096 notices with separate event and terminal byte caps of 65536 each |
| Aggregate notice, reply and session payloads | 512 MiB before the stricter Wasm memory check |
| Fixed Wasm memory | 512 pages, 32 MiB, minimum equals maximum |
| Constants and manifest | 4 MiB each, module at most 16 MiB |
| Register program | 200000 instructions, 8192 locals, 128 control and operand slots |
| Work | 20000000 bounded instruction visits, 4096 static watch sites |
| Output | 65536 UTF-8 bytes and a separate status |
| W | 2147483647 ms, including setup and cleanup |

The checker charges retained values through every possible notice.
It adds concurrent and sequential allocations, takes a maximum for
exclusive arms, and uses one arena per execution. Reaching an
unproved resource or time limit gives `WASM_RESERVE` or
`WASM_DEADLINE`. Before a prompt the launcher checks the pinned
engine, both JSPI functions, arguments, dependencies, modes, slots,
memory, stack, work, output, time and the absence of hidden prompts
and retries. The worker allocates the fixed memory, slot table,
preview and output areas before its ready message. S7 also checks
the installed provider policy on the explicit capped path. There
is no live fallback from an offline invocation.

The launcher prints the exact [S5 bounds](TASK.md#static-bounds).
W uses that virtual cost model. The executable charges the last
settlement plus setup, input bytes, per-turn and event costs, and a
conservative number of local visits in place of evaluator ticks.

There is also a physical cutoff. A responsive parent starts a
monotonic clock at launcher entry. It counts preflight against W,
starts a separate worker, checks the digest and bounds reported by
that worker and prints them before granting permission. It checks
elapsed time again on messages. At expiry it terminates the worker
and discards late replies. It reserves 100 ms at the end for shutdown
and the bounded output. A blocked execution worker cannot service its
own timer. The gate stalls one both before and after permission.

This envelope assumes the pinned engines with their normal stacks,
responsive local files, standard output and error streams, enough
process memory, and a scheduled supervisor. External process launch,
loading the script, a blocked parent or output sink, engine failure,
loss of scheduling and power failure are outside the bound. Expiry
is a host failure. There is no unconditional physical timing or cost
guarantee. The [provider checks](PROVIDERS.md#limits-and-failures)
share one remaining-time budget passed as a relative duration across
worker and child boundaries and anchored on each process's own monotonic
clock. A 250 ms reserve includes the final
100 ms above. A slow preflight that consumes the remaining turn
allowance refuses before the parent grants the run.

See [validation](VALIDATION.md) for the paired schedule checks,
byte mutations and negative controls.
