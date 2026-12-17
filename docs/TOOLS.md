# Format and check Parley source

Run `make build` in the repository root. Use the compiler in `build/`.
These file commands are offline. They need no database, SDK, account or
provider. A call reads at most 1 MiB of source plus a one-byte overflow
check. Put the option before the file. Use a path such as `./--json` for
a file named like an option.

| Command | Success on stdout | Refusal |
|---|---|---|
| `build/langc fmt FILE` | Canonical source | Syntax or formatting diagnostic on stderr |
| `build/langc fmt --check FILE` | Empty | Also refuses a byte difference with `FMT_DIFF` |
| `build/langc check FILE` | `ok` and LF | The existing diagnostic on stderr |
| `build/langc check --json FILE` | One JSON record and LF | One failure record on stdout and the same text diagnostic on stderr |

Success exits 0. A source, format or admission refusal exits 1. Usage,
file access, oversized input and output errors exit 2. Usage errors have
no report. A valid JSON invocation that cannot read its file still
returns a failure record. If stdout fails, discard its contents.
Use `build/langc why CODE` for the explanation and repair hint.

## Format without changing the input

```sh
build/langc fmt test/s9/spelling.lang > build/formatted.lang
build/langc fmt --check build/formatted.lang
build/langc check --json build/formatted.lang
```

Use a separate output file. Redirection to the input would truncate it
before the compiler could read it. Review changes before replacing source.

The formatter parses once. It can print well-formed syntax whose types,
laws or budgets will later fail. Always run the checker for admission.
Formatting the result again gives the same bytes.

- Print one declaration per line in source order with LF endings.
  Keep comment bytes in order, remove the line-ending CR and move comments
  inside a declaration or on its last line above that declaration. Preserve
  one blank line between top-level groups that had a gap. Drop leading,
  trailing and internal blank lines. Empty input stays empty.
- Write natural numbers in decimal without redundant zeros. Use JSON
  quoting for Text. Preserve Unicode scalars without normalization,
  escape control bytes including NUL, and write a slash as `/`.
- Preserve names and binder order. Merge adjacent typed binders of the
  same kind with structurally equal types. Combine curried lambda heads
  and use `Sigma (x : A) B` for dependent pairs. Use parentheses where
  precedence or associativity needs them.
- Distinguish list literals from systems. A list after `=>` needs
  parentheses. A list argument in a constructor result must stay separate
  from its boundary. See the [spelling vector](../test/s9/spelling.lang)
  and [expected bytes](../test/s9/spelling.golden).
- Keep omitted types implicit. Print the parsed form of `Dialog`, `dialog`,
  `step`, `converse` and `watchDialog`. These can also be names or fields.
  Never insert the inferred dialog state or collector summary type.

If the canonical output would exceed 1 MiB or the parser's nesting limit
of 1000, the command returns `FMT_SIZE` or `FMT_DEPTH` before writing.
Shorten the file or factor out a closed subterm. During checking, a
cocell can also expand past the internal 4 MiB lexer limit. For
`LEX_LIMIT`, shorten repeated names or reduce the number of fields.

## Read a check report

`build/langc check --json test/s9/progress.lang` returns the following line.

```json
{"schema":"parley-check-v1","ok":true,"counts":{"parsed":8,"typed":7,"laws_discharged":3},"entries":[{"kind":"entry","name":"body","prompts":0,"wall_ms":20002},{"kind":"entry","name":"other","prompts":0,"wall_ms":20002}],"diagnostics":[]}
```

`build/langc check --json test/s9/bad-law.lang` exits 1. It preserves
the progress before the bad proof.

```json
{"schema":"parley-check-v1","ok":false,"counts":{"parsed":4,"typed":2,"laws_discharged":1},"entries":[],"diagnostics":[{"code":"PATH_END","def":"bad","line":3,"col":3,"message":"the path at i1 is prompt \"yes\", but the type needs prompt \"no\"","hint":"Restore the required endpoint or supply a proof of the new path."}]}
```

Read the `schema` string before interpreting the fields. The file schema
is `parley-check-v1`. It is independent of storage format 1, workflow
ABI 1, the two descriptor versions and [MCP](MCP.md).

| Field | Meaning |
|---|---|
| `ok` | Boolean. True only after complete admission, including target checks. |
| `counts.parsed` | All submitted top-level declarations, including cells and cocells, after a complete parse. Zero for a read, lex or parse failure. |
| `counts.typed` | Submitted `def` bodies successfully checked or inferred before the first failure. Excludes the embedded domain, cell and cocell signatures and generated helpers. |
| `counts.laws_discharged` | Typed definitions whose evaluated result type under the outer function binders is a path. Includes `PathP`, aliases and inferred proofs. |
| `entries` | On success, one object per closed workflow `Entry` in declaration order, including aliases. Empty on any failure. |
| `diagnostics` | Empty on success. The first failure gives one object with `code`, `def`, `line`, `col`, `message` and `hint`. |

The three counts are nonnegative integers. A declaration rejected during
typing contributes to `parsed` alone. A later budget, lowering or verifier
failure keeps the completed typing and law counts. A definition of a path
*type* is a type, and a pair of proofs is a pair. Neither counts as a
discharged path. One proof of a path over a product counts once.
The [store](STORAGE.md) also records the bisimulation proof generated
for each cocell. Its admission receipt can therefore show more laws
than the source report.

Use the diagnostic code for branching. The message and hint are for the
reader. The definition is an empty string when none applies. The JSON
name retains long identifiers even where the legacy text diagnostic
displays a prefix. Locations use one-based lines and byte columns, with
the declaration start as a fallback. Both are null without a location.
Invalid bytes in diagnostic strings, including file names, become U+FFFD.

The command parses and checks the submission once. It records progress
during elaboration and takes budgets from the same admission pass used by
plain `check`. It neither launches the entry nor opens a store. The
existing nine MCP tools keep their original request and response schemas.

## Interpret an Entry under Q-S1-14

Each object has `kind` equal to `entry`, the source `name`, and unsigned
integer bounds `prompts` (P) and `wall_ms` (W). A helper returning a Task
and a scalar export have no row. Use `bounds` for a named runnable task.
A zero-prompt Entry still has a local time allowance.

```sh
build/langc check --json examples/skill/review.lang
build/langc bounds examples/skill/review.lang race
```

The race reserves both branches. The [source rules](TASK.md#static-bounds)
give 20002 ms once and 19 ms for each turn in this example. Its row has
P = 2 and W = 20040. The launcher prints `P=2 W=20040ms` on stderr before
dispatch. Neither number predicts the actual tokens or bill.

The source mock charges virtual time. On a supported host a separate
parent also measures monotonic elapsed time against W, including preflight.
It enforces expiry, discards late replies and reserves the last 100 ms for
shutdown and bounded output. Turn deadlines still apply. The guarantee
depends on a scheduled supervisor, responsive local files and output,
sufficient memory and the pinned engines. See [the host envelope](WORKFLOW.md#resource-limits-and-o7).

A successful report does not grant live permission or prove that a given
adapter can run the entry. The language permits at most 64 prompts.
[Provider preflight](PROVIDERS.md) also limits a serial pipe site to
42 turns and the complete request including history to 1 MiB. Only
tool-free ReadOnly Pi supports serial reuse. Codex turns are ephemeral.
The installed agy 1.5.14 lacks policy proof. Run the [checked examples](../SKILL.md)
with `--mock`.
