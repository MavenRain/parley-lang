# Source tokens for five matched workflows

The shared setup and five workflows take **442 tokens in Parley, 350 in
Python and 389 in Rust** with the pinned tokenizer. Parley uses fewer
tokens for the one-prompt and race definitions. Its explicit fault fold
and last-reply selection take more tokens here. This is a small source
comparison. It says nothing about prompt traffic, bills or runtime speed.

Each cell gives **UTF-8 bytes / tokens**. A workflow row measures the
additional definitions after the shared setup. The combined row measures
one concatenation with setup included once.

| Scope | Parley | Python | Rust |
|---|---:|---:|---:|
| Shared | 468 / 135 | 429 / 112 | 500 / 139 |
| One prompt | 54 / 13 | 90 / 21 | 79 / 21 |
| Retry | 289 / 76 | 183 / 43 | 200 / 46 |
| Fan-out | 204 / 55 | 165 / 45 | 155 / 45 |
| Race | 73 / 17 | 121 / 29 | 122 / 32 |
| Dialog | 548 / 146 | 429 / 100 | 437 / 106 |
| Combined | 1636 / 442 | 1417 / 350 | 1493 / 389 |

## What matches

All three inputs use a tool-free ReadOnly Pi fixture, no arguments,
`Draft` and `Review` prompts, a 10 ms deadline, 12 reply bytes, four
bytes per event, four events and 3 ms of cleanup. Success returns reply
text. A fault returns `failed` with a handled failure.

| Workflow | Behavior | Parley P | Parley W in ms |
|---|---|---:|---:|
| One prompt | Ask for a draft and report the result. | 1 | 20021 |
| Retry | Retry exactly once on `TimedOut`. Stop on every other fault. | 2 | 20040 |
| Fan-out | Wait for both. Keep the review if both succeed. | 2 | 20040 |
| Race | Report the first terminal result, including a fault. Settle the loser. | 2 | 20040 |
| Dialog | Use the draft reply as the next prompt on a private session. Take the last reply or fail on an empty list. Fuel is two. | 2 | 20040 |

[Parley](../examples/skill/review.lang) is the checked program from
[the skill](../SKILL.md). Its [14 cases](../test/s9/guide.txt) run on the
source oracle and both mock launchers. The [Python](../probe/tokens/py.txt)
and [Rust](../probe/tokens/rs.txt) inputs are syntax-checked excerpts.
They assume corresponding domain types, entry checks, lazy requests and
host operations for concurrency, tie order, cleanup, faults and sessions.
Rust assumes copyable configuration and reply text views that live for
the run. These excerpts have no supplied host implementation. Only Parley
was checked for execution, bounds, storage and proofs.

## Reproduce offline

The measurement used AArch64 Darwin, the [pinned compiler](../PIN),
Apple Clang 21.0.0, CPython 3.14.7 with its development headers,
tiktoken 0.13.0 and the `cl100k_base` mergeable ranks. The Rust syntax
check used rustfmt 1.9.0-nightly (cf7da0b727, 2026-03-30), edition 2021.
The optional [C probe](../probe/tokens.c) embeds the local interpreter in
isolated mode. No comparison file is executed. The normal build and
`make check` do not need the tokenizer, Python or Rust.

Use a local copy of `cl100k_base.tiktoken` as specified by
`tiktoken_ext/openai_public.py` in that release. Its size is 1681126 bytes
and its SHA-256 is
`223921b76ee99bde995b7ff738513eef100fb51d18c93597a113bcffe865b2a7`.
A cached file may be named `9b5ad71b2ce5302211f9c61530b329a4922fc6a4`.
The probe requires the local file and checks the digest explicitly.
It rejects URLs, never fetches ranks and disables cache writes.

Run each command in the repository root. Replace `/path/to/cl100k_base.tiktoken`
with that file. Use `PYTHON_CONFIG=python3.14-config` or the equivalent
absolute path for the same interpreter.

```sh
make build
build/langc check --json examples/skill/review.lang
build/langc fmt --check examples/skill/review.lang
make check-agents
python3.14 -I -B -m ast probe/tokens/py.txt
rustfmt --edition 2021 --check probe/tokens/rs.txt
shasum -a 256 examples/skill/review.lang probe/tokens/py.txt probe/tokens/rs.txt
shasum -a 256 /path/to/cl100k_base.tiktoken
make token-count RANKS=/path/to/cl100k_base.tiktoken
```

Expected input hashes before removing comments or empty lines follow.

```text
d186c1afd2f6415bc6d7f4641f03515dfeddc559db8d80c5e1b3cac615c04c56  examples/skill/review.lang
04361e55ff5d7f11284e75b489260d9ff8ba6d84ec833bfdfa608868a0f2d119  probe/tokens/py.txt
34ea5826f4f77e8a6a22306bcffdb89b9b643a5edd0a425a31bfd3b3042f0de9  probe/tokens/rs.txt
```

## Counting rules

1. Read LF-terminated UTF-8. End the Parley slice at the line beginning
   `-- Checked schedule data`. The remaining mock values and four laws
   are outside this comparison, as are runtimes, imports, builds and tests.
2. Use numbered headings 1 through 5 to split the rows. Omit empty lines
   and full comment lines starting in column one with `-- `, `# ` or
   `// ` in the corresponding input. Keep each code line's indentation,
   punctuation, annotations and final LF. The example prompts count as
   literals in source.
3. Call `CoreBPE.encode_ordinary` with the pinned splitting pattern and
   rank table, without special tokens, chat templates or padding. Check
   three token lengths first. `hello world` gives 2, `2 + 2 = 4` gives 7
   and `antidisestablishmentarianism` gives 6.
4. Count each row independently. For the combined result, concatenate
   all retained lines in original order and tokenize again. BPE merges
   can depend on adjacent bytes.
