# Checked storage

The compiler stores a graph of checked parley-lang declarations in one
`parley.db`. Each name refers to immutable content. Several names may
share a key and later change independently. The file contains Core,
types, proof evidence and lookup tables. It contains no input files,
provider objects, compiled modules or prompt history. Source literals,
including any text used as a prompt, are part of the checked graph.
Do not put secrets in them.

## Commands

Run `make build` first. Use `build/langc` with an optional `--db PATH`
before the verb. The default is `parley.db` in the current directory.

| Verb and arguments | Effect |
|---|---|
| `add FILE` | Check a nonempty batch in source order. Insert or replace each binding by name. Keep other names. |
| `type NAME` | Print the resolved type. A cell uses its checked parameter and index telescope. A cocell uses its public type constructor. |
| `find 'SIGNATURE'` | Check one type against the stored environment and compare by kernel conversion. |
| `refs NAME` | List the direct outgoing dependencies. |
| `callers NAME` | List the direct incoming dependencies. |
| `dependents NAME` | Follow incoming edges transitively, once per binding. |
| `rename OLD NEW` | Change one public name. Require a fresh, legal identifier. |
| `export SNAPSHOT` | Copy a verified read snapshot to a new file. |
| `import SNAPSHOT` | Validate a snapshot and create the selected database at a new path. |
| `why CODE` | Explain a refusal and give a fix hint without opening a file. |

Queries return one JSON object per match, in name order. An empty
match set prints zero rows. The key is 96 hexadecimal digits. A
missing name fails. A cell block and a cocell's generated definitions
each have one public graph binding. Members remain available when
checking a type or declaration. Use the block's leading name for
graph queries and rename. Only `add` reads a program file.

For example, start with unused paths under `build`.

```text
build/langc --db build/index.db add test/s3/graph.lang
build/langc --db build/index.db add test/s3/change.lang
build/langc --db build/index.db rename via middle
build/langc --db build/index.db callers middle
build/langc --db build/index.db refs middle
build/langc --db build/index.db export build/saved.db
build/langc --db build/restored.db import build/saved.db
build/langc --db build/restored.db find Nat
```

The second add checks only `seed`. It reports one check, zero dependent
checks, four rehashes, one law and four budgets. After the rename,
`refs middle` returns `seed` and `callers middle` includes `nextUp`.
A later source file must use `middle`. No command edits the source.

## Format 1

The application id is `0x504c5931` and `user_version` is 1. A new
database gets its schema in the first add transaction. Unknown ids,
unknown versions and unversioned files containing tables fail closed.
There is no migration from another language or an earlier experiment.

The key is the entire 48-byte SHA-384 digest of the following sequence.

```text
70 61 72 6c 65 79 2e 64 65 66 00 01
uleb(core byte count) core
uleb(type byte count) type
```

The prefix is ASCII `parley.def`, a zero and the version byte. Counts,
ordinals and indices use shortest unsigned LEB128. Natural literals and
universe levels use eight bytes, most significant first. Every string
and every variable sequence has a length or a count, or a length fixed
by its enclosing telescope. No pointer, location, source formatting,
database row number or spelling of a user name enters the digest.

- [tree.c](../src/db/tree.c) defines the tag table and operation table.
  The Core header gives the version byte, a kind byte (1 definition,
  2 cell block, 3 cocell), then definition, family and constructor
  counts. The payload gives families, constructors, definition records
  and the list of dependencies erased during elaboration (tagged as 0 for
  definitions, then 1 for cell families). A definition record stores the
  reflexivity flag, checked annotation or synthesized type and checked
  body. The separate type stream gives the version, definition count and
  quoted, resolved types. A cell's checked telescope, result universe,
  fields and boundaries live in its Core.
- A variable stores a de Bruijn index. A reference records the kind of
  target by context. Tag 0 selects an embedded domain ordinal. Tag 1
  selects a member of the current block. Tag 2 gives a member ordinal,
  all 48 bytes of the target key and a role byte. The bits are reference
  (1), general conversion (2), endpoint (4), arithmetic (8) and
  annotation (16). Grouping keeps internal recursion local to the
  admitted cell or cocell. Other references must lead to earlier nodes.
- The tag tables, domain order and evaluation rules belong to this
  format. Change the version and hash domain before an incompatible
  change. The [O2 measurements](../probe/CAPABILITY.md#checked-definitions-and-updates)
  cover checked inputs and substitutions at each candidate width.

### S4 additions to format 1

No existing tag, domain ordinal, role bit, schema or hash prefix changes.
The new domain declarations follow all S3 declarations. References to
program members still use their block or key. New source must avoid the
new reserved names. A stored S3 binding such as a cocell or cell called
`Agent` retains its identity and key. Core builtins and embedded domain
names take precedence over colliding stored S3 names in new source and
`find`, so legacy cell or cocell members cannot hijack core operations
or domain projections. Rename a colliding top-level binding before
querying or referencing it by name in that graph; `rename` updates
top-level binding names only, so colliding non-root members require
replacing the block if referenced from new source.

- Core tag `0x13` encodes a Text literal. A shortest unsigned LEB128
  gives its byte count followed by that many UTF-8 bytes, including
  embedded zeroes. Check length, availability and validity before use.
  Different source escapes for the same bytes share a key.
- Operation tags `0x40` through `0x44` represent Text, append, length,
  compare and decode, in order. Their instance and field numbers are
  zero. The decoder target is an ordinary type argument. Sum cases
  and projections use the checked cell encoding. The reader validates
  arities and projection indices against the embedded domain.
- The [local codec](DATA.md#local-cell-codec) and data bounds belong
  to these new operations. An incompatible change to them requires
  versioning. Use an S4 reader for files containing S4 data.

### S5 additions to format 1

The Task operations append to the format 1 table. Every earlier
operation, reference, domain ordinal and hash prefix keeps its meaning.
Use the S5 reader for graphs with these operations. The same reserved
name rules apply to new names such as `both` and `ask`.

| Tag | Operation | Core arguments |
|---|---|---|
| `0x45` | Task | Result type |
| `0x46` | done | Result type and value |
| `0x47` | then | Task and continuation |
| `0x48` | both | Two tasks |
| `0x49` | first on tasks | Two tasks at the same type |
| `0x4a` | watch | Agent, Prompt, Limits, seed, step and finish |
| `0x4b` | Task interval cell | Checked pair of faces and interval |

The field is zero. The instance is zero except for the interval cell,
whose instance is 0 through 8 in [law order](TASK.md#nine-interval-cells).
The old unary projection keeps its tag. The type argument of `done`
lets replay check an intermediate result after specialization. The
domain functions for `ask`, Task `map` and the nine pairs of faces
follow the S4 declarations, as do the four B8 cells. All use existing
reference encodings. No turn cursor, mock record or completion stamp
enters the database.

A task budget obligation begins with bytes `54 01` (tag and version).
Shortest unsigned LEB128 values give P, W, event slots, event bytes,
reply bytes, input count and per-input bytes in that order. One byte
records whether a write is possible. For a single read-only turn with
a 10 ms deadline, 3 reply bytes, one one-byte event and 1 ms cleanup
the evidence is `540101b09c01010103000000` (P 1 and W 20016 ms).
Scalar evidence still starts with the format byte. Budgets are checked
evidence outside the definition key. Incompatible changes need explicit
versioning.

### S6 workflow obligation replay

Format 1 syntax tags, domain ordinals, hash prefixes, schema tables and
all four independent key vectors are unchanged in S6. Admission and
affected updates additionally run [workflow lowering and verification](WORKFLOW.md#checked-entry-and-control)
on every `Entry`, replaying fixed memory, work, stack, supervised timer
(`WASM_DEADLINE`, `WASM_RESERVE`) and residual demand (`REFUSE_RESIDUAL`)
obligations before committing. A failed replay rolls back the database
and preserves the prior graph.

### S8 additions to format 1

The [dialog operations](DIALOG.md) extend the table without changing
the meaning of any earlier byte. Instance and field are zero. Use
the S8 reader for the new tags. Existing names and fields with these
spellings still resolve before the new operations.

| Tag | Operation | Core arguments |
|---|---|---|
| `0x4c` | Dialog | None |
| `0x4d` | dialog | State type, transition, seed |
| `0x4e` | step | Dialog and Reply |
| `0x4f` | converse | Agent, Prompt, Limits, fuel and Dialog |
| `0x50` | watchDialog | The five converse arguments, observer seed, event handler, terminal handler and summary type |

The Task record keeps its version. Recompute the session reservation
from the checked sites on every admission and affected replay. Recheck
the state and handlers, fuel, permission and capacity, then repeat
workflow lowering for each affected Entry. No lease, session history,
provider record or transport data enters the encoding. Regenerating
a reflexivity witness also refreshes its endpoint dependencies. A
change through zero fuel can erase or restore a reference in a
normalized endpoint.

An introduction or `step` can appear outside a Task. Check each
under its binders. In a term or a direct written annotation the Core
retains the operation. Recheck its finite observation before replaying
a dependent law, even on a transitive change. Keep the dependencies
of the source. Reading a captured prompt while simulating a transition
does not add a direct dependency on that branch's prompt. A nested
type that can erase the operation keeps its conversion guard.

The [MCP server](MCP.md) uses the same transactions and checked graph
operations. It never stores a protocol envelope or a diagnostic.

### Independent vectors

The tests use `shasum -a 384` results for hand-framed inputs and compare
the exact payloads and keys. For `def seed := 1`, the input has 42 bytes.

```text
core  0101010000000a0000000004000000000000000100
type  01010a00000000
key   6002a9d48339e8e2792bb65666a38317af175ea4baf3a1f1781d377ecdd5458918fe4f33b9ccf5ccce7ef99f0775c79a
```

For `def mirror : Nat := seed`, the input has 85 bytes. Concatenate the
three Core lines before adding the length.

```text
core  0101010000000a00000000020200
      6002a9d48339e8e2792bb65666a38317af175ea4baf3a1f1781d377ecdd5458918fe4f33b9ccf5ccce7ef99f0775c79a
      0100
type  01010a00000000
key   4a94e475d7ec06d8d7f8e78cde707024dc51fc3d88fb67f6a07490363badfc01c6683a2019295221d19d99d8a1662cf9
```

The input for `def a := "a\u0000b"` has 38 bytes. The literal bytes
are `61 00 62`.

```text
core  0101010000000a40000000130361006200
type  01010a40000000
key   a67d2e7eb156e5551616c75e457861b4f6be42e93cd1609c9b0d64623e4bba4aa7600a83c31e595fab3c3443ed197954
```

The 62-byte input for `def ready := done 1` contains `Nat` twice
in Core, first in the annotation `Task Nat` and then as a parameter to
`done`. The budget is separate.

```text
core  0101010000000a450000010a000000000a460000020a0000000004000000000000000100
type  01010a450000010a00000000
key   d7200cd850b5ed00b681addafc6e4f1b7b16f7df41440cf9e59cb91d6fc179f56a09172a0431333686dba55e4c219a80
```

## Rows and identity

| Table | Meaning |
|---|---|
| `def` | Immutable key, canonical Core and resolved type bytes. |
| `name` | Stable live slot, program namespace, display name, current key, member labels, conversion slots and a row checksum. |
| `member` | Names reserved by each block, including constructors, fields and generated definitions. |
| `dep` | Immutable explicit and conversion edges between keys. |
| `link` | Owner slot, occurrence number, target slot and a flag for the type stream. An index supports reverse traversal. |
| `law` | Statement and checked proof for a path, including paths under function binders. |
| `obligation` | Conversion roles and normalized guards, contract type, scalar or Task resource evidence. |
| `state` | One revision, logical graph checksum and checksum over the schema, revision and graph checksum. |

Two aliases may have equal keys. A caller of one must still follow
that particular binding when the aliases diverge. `link` records this
choice per occurrence, outside the canonical bytes. It tracks the
current graph. `dep` also retains historical versions. A new key hit
requires byte equality of **both** stored streams. An unequal hit
aborts even if the writer already inserted another new row.

The kernel distinguishes two cell families declared separately, even
when their bytes agree. Type comparison checks the live targets of
the type stream as well as its bytes. Conversion guards retain the
corresponding slots for normalized inputs. Switching between such
families must preserve typing, including through an erased alias.

Rename checks the header, state, selected name, labels and definition,
then updates one name row and advances the revision. It leaves links,
keys, callers, proof evidence and other name rows alone. Its work is
independent of the number of callers. An add or graph read verifies
the full logical checksum, including old rows. Name tags allow local
rename checks. These checks detect damage. They provide no proof of
who produced the file. Use compiler-produced snapshots from a trusted
source. Rechecking the proofs of arbitrary externally authored SQLite
files is outside this interface.

## Updates

1. `BEGIN IMMEDIATE` fixes the writer snapshot. Parse the file once.
   Check the domain and collect the submitted names. Restore unchanged
   declarations from Core as their dependencies become ready. Keep the
   old links for impact analysis. A replacement cannot refer to a
   pending caller of itself.
2. Check each submitted declaration once. The counter advances at the
   checker entry point. Preserve one checker fuel allowance across the
   domain and batch. Record explicit uses and unfolded values, including
   references erased by elaboration. Reconstruct dependents in
   dependency order. Substitute current target keys, re-encode the
   terms and types and hash them. Reuse unchanged derivations.
3. For a changed value, replay affected premises. Recompute interval
   endpoints under fresh arguments and regenerate a reflexivity witness
   from the new left endpoint only if both ends agree on a constant
   line. Recheck finite indices and `AddFits` and `MulFits` literals.
   Replay append size, limit fields and model identifiers in terms under
   their binders before evaluating affected annotations. These reads use
   the arithmetic role. A type can normalize away the operation itself.
   Use general conversion evidence for its data premises and for unfolded
   decoder targets. Compare resolved annotations. For other unfolded inputs require the
   recorded normal forms to match under the proposed bindings. When
   that evidence no longer suffices, supply the dependent declaration
   in the batch for a fresh check. A valid program may need this even
   if another derivation exists.
4. On each new or affected definition, repeat the [Task analysis](TASK.md#static-bounds)
   with the proposed operands and limits. Replay includes both watch
   handlers, all reachable match arms, permission checks and Entry input
   limits. Direct Task proofs use the outer interval obligation. A path
   application can keep its symbolic faces in the same environment.
   Nested conversions keep their guards. Store a new valid budget.
   An unprovable bound or invalid face aborts the update. Run the shared
   scalar lowering and verifier on each new or affected scalar entry.
   Record words, stack, steps and input counts. A changed loop
   or memory requirement can fail even when its signature stays fixed.
   Preserve the [kernel limits](KERNEL.md#limits). The storage path
   emits no Wasm.
5. For a changed resolved type, including a changed inference, require
   every old transitive dependent in the same file. Replacing an
   intermediate declaration does not cut off its old callers. A cell
   block's whole constructor interface counts as its signature. Supply
   affected blocks when an unfolded value changes their checks.
6. Insert new content and replace live bindings and occurrences in the
   transaction. Check symbol uniqueness over the complete view. Seal
   the graph and require the original revision when advancing it.
   Commit once. On refusal roll back, including any new schema.

`add` reports checked declarations, additional dependent checks,
rehashes of stored dependents, exact key reuses, laws, conversions and
verified scalar and Task budgets. Reused proofs still require valid premises.
The counter for dependent checks must be zero. An explicitly supplied
repair is a submitted declaration. Reads reconstruct the live graph
and an add also scans retained history for integrity. S3 makes no
claim of constant-time reads or garbage collection.

## Failure and recovery

The [pinned SQLite build](../PIN) has `SQLITE_THREADSAFE=0`. The CLI
uses one thread and serializes all calls, including the backup connection.
Separate processes use SQLite locking. Each writer enables and verifies
foreign keys. A reader sees the old or new committed graph. Export and
import copy one read transaction through the backup API. The destination
uses rollback journaling. Both handles close before a same-directory
hard link publishes the new file without replacing an existing path.
Use a filesystem that supports hard links. After an abrupt process exit,
reopen through a writer for journal recovery. Never distribute a live
database with a pending journal.

A refusal exits 1 with a JSON diagnostic on stderr. It gives the operation,
stable code, name or storage step, constraint, fix hint and source
coordinates when known. `why CODE` prints detail. For example, a
`PATH_END` diagnostic names the broken law and endpoint. A
`DB_REPAIR` diagnostic identifies an omitted caller. Fix the batch
and retry it as a unit.

| Codes | Response |
|---|---|
| `DB_OPEN`, `DB_BUSY`, `DB_FULL`, `DB_IO`, `DB_INTERRUPTED` | Check the path, locks and volume. Reopen and retry the complete operation. |
| `DB_VERSION`, `DB_CORRUPT` | Preserve the file. Use the matching version or restore a verified snapshot to a fresh path. |
| `DB_CONSTRAINT`, `DB_CONFLICT`, `DB_COLLISION` | Check bindings, revision and destination. Investigate any unequal-byte hit before retrying. |
| `DB_REPAIR`, `DB_CONVERSION`, `DB_CYCLE` | Supply the affected closure, reestablish the proof or break the cycle. |
| `DB_NAME`, `DB_MISSING`, `DB_SIGNATURE` | Choose an available legal name or correct the lookup. |
| `DB_LIMIT`, `DB_ENCODING` | Reduce input or check the pinned implementation. |

The CLI bounds each live count and encoded ordinal at 65536 and each
canonical stream (`core` and `type`) at 16 MiB, streaming both into
SHA-384. The compiler arena is 1 GiB. Source input is at most 1 MiB.
Resource exhaustion can refuse an otherwise valid graph. Both the
scalar Wasm ABI and the S6 workflow `Entry` obligations run on check
and database replay.

## Port record

Q-S1-11 (a) selects errand-lang commit
`6e2f63ef95ab55cdcb1518089db327af6e8160a0`, tree
`921783a06b5ea5deeef700260e11a97076ee885f`. Source, tests and
dependencies were read from that commit. The [MIT](../LICENSE-MIT)
and [Apache-2.0](../LICENSE-APACHE) files match. Retain copyright
2026 Onyeka Obi and the choice of either license.

| Pinned source | Port and changes |
|---|---|
| `src/db/db.c`, `db.h`, Makefile and PIN | Retain connection checks, foreign keys, schema version checks and the TinyCC build. Share the offline SQLite 3.54.1 object with the S1 probe. Use strict tables, state and row checksums. |
| `src/db/tree.c`, `tree.h` | Adapt the byte buffer, tags, de Bruijn representation, LEB128 and big-endian integers. Add checked parley-lang Core, group members, roles, quoted types and a bounded decoder. |
| `src/db/fr.*`, `poseidon2.*` | Inspect the old field and hash dependency. Q-S1-10 selects OpenSSL EVP SHA-384 and 48-byte references here. |
| `src/db/store.c`, `store.h`, checker | Adapt the transaction, type comparison, reverse closure and rename. Separate snapshot reconstruction, replay and publication. Keep per-occurrence aliases and compare full bytes on reuse. |
| `src/db/query.*`, `export.*` | Adapt reverse SQL traversal, type lookup and tree decoding. Query live slots and use conversion for signatures. Interchange uses a closed database snapshot. |
| `test/dbtool.c`, `test/db/` | Adapt alpha, order, references, recheck, round trip and name cases. Add path and budget mutants, a forced full-key collision, rollback and reader tests. See [validation](VALIDATION.md). |

SQLite is public domain. The offline archive and hashes are in
`vendor/`. The build uses local OpenSSL libcrypto (Apache-2.0).
The gate needs no downloads or external services.
