# Checked workflow data

S4 implements B1 to B5 and the data part of Event. Run `make build`
and use the local compiler. Nothing here dispatches a prompt.

```text
build/langc check test/s4/decode.lang
build/langc eval test/s4/decode.lang short
build/langc eval test/s4/decode.lang trailing
build/langc eval test/s4/reply.lang probeCounts
build/langc eval test/s4/event.lang unknownTool
```

The first decode returns `Ok Review DecodeFault skip`. The second
returns `Err Review DecodeFault InvalidSyntax`. Both commands succeed.

## What runs

| Layer | Accepted | Boundary |
|---|---|---|
| Checker | Literals, checked constructors, projections, exhaustive folds, functions and paths over data | Prove the relevant bound or codec at each use. The file also has to pass scalar verification. |
| Source evaluator | Closed data, successful and failed decodes, and typed library functions | A non-entry takes no CLI arguments. Use a definition to apply a function to text. |
| [Store](STORAGE.md) | The same checked declarations, including dependencies in types, proofs and bounds | Writes rehash and replay affected obligations. A stored program does not run a task. |
| [Wasm](KERNEL.md) | The existing scalar ABI, including closed observations that normalize to scalar code | No text, record, decoder or stream ABI. A required runtime text or decode operation fails with `REFUSE_RESIDUAL`. |

The files in [test/s4](../test/s4) give the exact syntax. The gate
checks the entire ABI of each positive file, runs the module scan and
compares every entry on Node and Deno.

## B1. Text

`Text` is an immutable sequence of well-formed UTF-8 bytes with a
known byte count. Double quotes delimit a literal. JSON escapes work,
including paired UTF-16 surrogate escapes for a supplementary scalar.
A lone surrogate, non-shortest encoding, incomplete scalar or scalar
above U+10FFFF fails with `LEX_UTF8`. Bad escapes, raw control bytes
below 32 and missing quotes fail with `LEX_TEXT`. Use `"\u0000"` for a
zero byte. A zero inside a value never ends it.

- `length "aé水🚲"` returns `bytes 10`. The empty string has zero bytes.
- `compare` compares unsigned bytes, then lengths for equal prefixes.
  The results are `Less`, `Equal` and `Greater`. There is no Unicode
  normalization or locale dependence.
- A value holds at most 65536 bytes. The reader validates and measures
  before allocation and copying. For `append a b`, the checker proves
  that the second length fits the remaining capacity. Either empty
  operand makes the operation safe even with an unknown other operand.
  An unproved or excessive size gives `TEXT_BOUND`.

The CLI reserves the ordinary 65536-byte normal form buffer plus up
to six output bytes per input byte for the largest direct Text payload
of a constructor or a standalone Text. This covers a maximum escaped
reply or snapshot. Larger composite normal forms can fail with
`EVAL_PRINT`. The CLI never reports a truncated value as a success.

## B2. Limits

`millis` and `bytes` wrap Nat. Their projections are `millisValue`
and `byteCount`. Nat divisors still need `NonZero Nat`. A positive
literal carries evidence and `nonZero 0` returns `none`.

The following are the current implementation limits. All five fields
must reduce to values in range when building `limits`. A failed check
gives `LIMIT_RANGE`. The unit wrappers themselves preserve the full Nat.

| Field in order | Type | Inclusive range |
|---|---|---|
| `turnTime` | Millis | 1 to 2147483647 |
| `replyBytes` | Bytes | 0 to 65536 |
| `eventBytes` | Bytes | 0 to 65536 per notice |
| `eventCount` | Nat | 0 to 4096 |
| `cleanupTime` | Millis | 0 to 2147483647 |

For `limits (millis 1) (bytes 37) (bytes 65536) 0 (millis 0)`,
`reservedSlots` returns `pair 0 1` and `reservedBytes` returns
`pair 0 37`. The first component covers notices and the second covers
the terminal result. At most 4096 times 65536 event bytes fit in
268435456 bytes. The final reply has its own allowance. These figures
cover payloads only. Later stages must account for representation,
queue overhead, cleanup and concurrent resources before allocation.

## B3. Prompt, Reply and Usage

`prompt s` wraps Text. `reply s u` stores final Text and Usage.
`promptText`, `text` and `usage` project those fields. An empty final
text is valid. Stream notices do not change the stored final text.

`counts` takes five `Option Nat` values in order. The projections are
`inputCount`, `outputCount`, `cachedRead`, `cacheWrite` and
`reasoningCount`. Preserve each provider total. Never add cache or
reasoning subsets to it. Preserve an unreported field as `none` and a
measured zero as `some 0`. For the [recorded sample](../probe/CAPABILITY.md)
the three reported counts give
`counts (some 11118) (some 5) (some 0) none none`.
There is no field for reasoning text.

### Local cell codec

`decode C` has type `Text -> Result C DecodeFault`. It accepts a
complete JSON value with optional surrounding JSON whitespace. Each
cell is an array containing its zero-based constructor ordinal followed
by exactly its fields in declaration order. Nested cells use the same
rule. For the Review cell in [decode.lang](../test/s4/decode.lang),
`[0]` means skip and `[1,[0],7,true,"done"]` means
`detail pass 7 flagYes "done"`. Field names do not enter this encoding.
Use the checked constructor order. No provider schema is assumed.

A target must be a closed, nonempty point cell in Type 0. The checker
visits every arm. Fields may be Nat (unsigned decimal integer through
18446744073709551615), Flag (boolean), Unit (null), Text (string) or
an earlier eligible cell. Parameters, indices, dependent, recursive,
function and path fields, simultaneous blocks, cocells, Limits, InputLimits and
Agent are excluded, including through nesting. The latter three require
separate constructor checks. The signature allows 16 cell levels,
32 fields per constructor and 256 total constructors and fields after
expansion. A target outside this fragment gives `REFUSE_CODEC` at check time.

| Error value | Condition |
|---|---|
| `TooLarge` | Over 8192 input bytes, 32 JSON levels or 512 JSON values, counting the root. |
| `InvalidText` | Invalid input bytes at the raw boundary or an unpaired surrogate escape in a JSON string. |
| `InvalidSyntax` | Bad JSON syntax or a trailing non-whitespace byte. |
| `WrongShape` | Valid JSON with the wrong tag, arity, field type or integer range. |

The byte limit is checked first, then UTF-8. The bounded parser checks
the complete syntax before the typed pass. A malformed payload produces
an `Err` value. Compiler resource failures remain compiler diagnostics.

`Ok A E a` and `Err A E e` are ordinary cell constructors. `pure` and
`map` use an expected Result type. `bind` can infer the output from its
function. Both operations transform success and preserve the error
type and value. See [result.lang](../test/s4/result.lang).

## B4. Agent

`Antigravity`, `Codex` and `Pi` each take a model identifier and one of
`ReadOnly` or `WorkspaceWrite`. Use `model` and `permission` to project
them. The identifier must reduce to 1 to 128 ASCII bytes. It starts
with a letter or digit and continues with letters, digits, dots,
hyphens or underscores. A bad identifier gives `AGENT_MODEL`.

There are no flag, URL, credential or tool grant fields. The name rule
checks syntax only. It cannot identify a secret pasted into a name
and does not check which models a provider offers. Keep secrets out
of source and storage. The [S7 host](PROVIDERS.md#supported-modes)
checks the requested mode and refuses an unenforceable one before dispatch.

## B5. Failures

All three providers share `Fault`. The arms in order are `Refused`,
`TimedOut`, `Over`, `Limited`, `Denied`, `Unavailable`, `Cancelled` and
`Broken Reason`. The only Reason values are `Transport`, `MalformedReply`,
`LostSession`, `ProcessExit` and `UnknownReason`. The
[fault laws](../test/s4/fault.lang) give every case a distinct result.
[S5](TASK.md) injects each fault into the source runner. S7 checks all
of them through each SDK interface and the generated workflow.

Use `DecodeFault` for a local data error. A host argument refusal such
as `EVAL_ARGS` and a storage refusal such as `DB_CONVERSION` remain
separate CLI errors. None becomes a provider fault.

## Event and later checks

An event is `Delta Text`, `Snapshot Text` or `Tool (pair kind phase)`.

| Tag | Cases |
|---|---|
| Kind | ReadTool, WriteTool, RunTool, UnknownKind |
| Phase | Started, Updated, Succeeded, Failed, UnknownPhase |

There is no payload, command, identifier or internal reasoning field
on Tool. Unknown tags have a closed representation. A snapshot carries
one complete text value. Empty text, multibyte values, missing counts,
local decoder errors and static limits are tested now.

The [O5 checks](../SPEC.md) span several stages.

- [S5](TASK.md#scoped-observation) tests mock stream order, snapshot
  replacement, event count and byte overflow, terminal faults, duplicate
  terminals, late events and cleanup with a separate terminal slot.
  The decoder excludes InputLimits along with Limits and Agent so a
  decoded value cannot bypass constructor checks.
- [S6](WORKFLOW.md#abi-1) defines and tests ABI 1 memory layout, tags,
  offsets, ranges, UTF-8, missing vs measured-zero usage, overflow,
  late records and preflight checks on both Wasm hosts.
- [S7](PROVIDERS.md) assembles split UTF-8 across adapter chunks,
  rejects incomplete final input and tests final text, usage,
  confidentiality and fault mapping on both engines.
- [S8](DIALOG.md) folds each turn once and can retain a checked
  summary per terminal. Neither streams nor sessions can escape.

O7 bounds the offline mock envelope in [WORKFLOW](WORKFLOW.md#resource-limits-and-o7)
and checks expiry supervision on Node and Deno. S7 extends the host
checks to provider turns. [S9](TOOLS.md) reports the same Entry bounds
in `check --json` and checks them against both launchers.
