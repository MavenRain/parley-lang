# Which prompt workflows to port

Surveyed 2026-12-13 for [R4, R9 and S10](PLAN.md). Start with a bounded
parallel review, a retrying pipeline and a review panel. These exercise
the most common combinations in the local scripts. Keep input preparation
and file updates in errand-lang.

**Use measured in this survey** was zero workflow executions and zero
workflow prompts. I inspected source as data and did not use session
history, credentials or transcripts. The standalone SDK observations in
[CAPABILITY](../probe/CAPABILITY.md) are separate. All frequencies below
are static, with no claim about traffic, popularity, spend or success.

## Population and counts

I started with `~/.claude/workflows` and looked for the filenames in other
scripts and agent configuration. I also searched independently for direct
calls and command wrappers, so a caller did not need to name a known file.

| Screen | Files | What the count means |
|---|---:|---|
| Selected extensions | 93,784 | Paths under the seven roots, before content deduplication |
| After two more virtual environment exclusions and SHA-256 deduplication | 55,808 | One representative per digest |
| Extensionless executable screen | 1,663 | 879 shebang hits, 828 outside the extra virtual environments, 420 new digests |
| Union | 56,228 | Distinct contents |
| Path and 1 MiB limit | 55,904 | All 18 files over the scanner's evaluation limit were larger than 1 MiB |
| UTF-8 | 55,895 | Nine undecodable files excluded. 55,545 in Documents, 278 in .claude, 55 in .codex, 15 in .gemini and 2 in .config/opencode. No other distinct representatives. |
| Direct JavaScript `agent` call | 1,028 | 5,534 syntax nodes before removing variants |
| Filtered direct-call group | 809 | 802 in Documents and 7 in .claude. 4,562 sites. See the last filter below. |

Deduplication removes exact copies. Variants can share most of their
code. A single call in a loop may stand for many turns. An uncalled
helper may stand for none. File counts overlap.

### What the 809 files express

| Syntactic predicate | Files | Sites |
|---|---:|---:|
| `parallel` or `Promise.all` or `Promise.allSettled` | 533 | 878 |
| `pipeline` | 320 | 322 |
| Review helper | 472 | 672 |
| Parallel and review helper in the same file | 338 | file intersection |
| Retry helper | 52 | 294 |
| Judge or panel helper | 337 | 337 |
| Judge and parallel in the same file | 245 | file intersection |
| Judge and pipeline in the same file | 245 | file intersection |
| `race`, `Promise.race` or `Promise.any` | 0 | 0 |
| Explicit session continuation by the rules below | 0 | 0 |
| Direct file calls or HTTP calls by the rules below | 0 | 0 |

A judge helper alone does not establish a multi-member panel. Twelve
files match the narrower `panel`, `judges.map`, `panel.map` or
`votePrompt` predicate. These include versions of one panel family.
The panel in the ranking was inspected for fan-out and adjudication.
Similarly a review helper and a parallel call may work on different data.
A retry can also be an ordinary branch without a helper.

For comparison, in the 1,028-file group a loose substring screen found
516 retry, 864 judge, 271 session, 6 race, 415 file and 50 HTTP markers.
For example, a heading about resuming work can occur in text without
a resumed SDK session. File references often instruct a worker or occur
inside sample text. The parser does not count text inside a string as
a call. Dynamic dispatch, aliases, generated code and unsupported file
grammars can still hide behavior. Zero matches never prove absence.

### Callers and wrappers

The 11 source files directly under `~/.claude/workflows` include six
with direct agent calls. Treat `pf-lib.js` as shared code. Lines
1211 to 1290 match `projection-first.js` lines 1133 to 1212 by SHA-256.
The five drivers left have 3, 4, 4, 4 and 4 direct sites respectively
in the chunk template, audit, context review, section pipeline and
projection-first workflow. The five remaining source files do indexing,
resolution, projection, assembly or testing.

In the UTF-8 population 190 files mention one of these names literally,
173 under Documents and 17 under .claude. Counts include self references
and historical variants. An independent config sweep of 268 Markdown or
TOML paths, 194 distinct, found zero exact filename references.

| Filename | Files mentioning it | Of these, under Documents |
|---|---:|---:|
| `pf-lib.js` | 76 | 62 |
| `ctxcat-review.js` | 71 | 69 |
| `ctxcat-resolve.js` | 56 | 53 |
| `projection-first.js` | 31 | 28 |
| `TEMPLATE-chunk-driver.js` | 26 | 25 |
| `pf-assemble.mjs` | 18 | 13 |
| `audit-rule-verify.js` | 8 | 8 |
| `orbgrand-round.js` | 2 | 1 |

For example, `ctxcat-shard-harness/harness.mjs` lines 10 to 12 and
67 to 75 load the review source with mock operations. The index
validator in `ctxcat-b1b3-harness` lines 29 to 41 reads files.
`pf-assemble.mjs` lines 50 to 71 assembles a file. A mock, a validator
and a generator cannot establish live adoption.

The broad process screen yielded 50 Python sites in 25 files, four
TypeScript sites in three files, and one literal shell command. That
screen includes tests, substring matches in arguments and maintenance
tools. There were 7,438 TypeScript-family files, zero direct bare
`agent` matches in them. Five checked examples show why process support
belongs behind the adapter.

| Example relative to Documents | Static observation | Keep outside the prompt algebra |
|---|---|---|
| `gpt6/pi-progress-guard/trials/ollama.ts`, 39 onward | One Pi spawn, print mode, no session, tool and context switches, timeout | CLI options, model setup and process control |
| `screenpipe/packages/sync/src/index.ts`, 717 to 762 | HTTP at 218, CLI availability at 300, a timed prompt at 333, file output at 434. Two process hits include only one prompt site. | Collection and writing stay separate from extraction |
| `xerj-474-wt/tools/xerj-code/swebench/gen_predictions.py`, 71 onward | One Claude print-mode call site with structured output, turn cap and timeout | Harness, files and evaluation. Map only prompt, decode and deadline. |
| `toasty/scripts/rewrite-changelog.sh`, 106 onward | One Claude print-mode call site consuming piped input | Producing the input and rewriting the file |
| `toasty/scripts/claude-triage-pr.sh`, 149 to 159 | One more print-mode call under `env`, missed by the literal shell command rule and found by text search | Environment, tool allowlist and external updates |

Claude is evidence for a workflow shape only. Q-S1-3 fixes three other
adapters. A provider's internal tool iterations are distinct from calls
issued by the parley-lang entry.

## Ranked S10 ports

Rank by matched patterns, whether the prompt portion can be isolated,
and whether a mock can decide equivalence. Scope the port to that
portion. A mention count alone rewards maintenance code. Use synthetic
inputs and deterministic replies. These are proposed tests, with no
execution in S1.

In these fixtures one prompt has a 10 ms virtual deadline and 1 ms for
local cleanup. An upper bound on time spent waiting is 11 ms times the
prompt cap, even if work is serialized. The checker also has to charge
bounded local steps, startup and teardown per SPEC. The test data fixes
role availability. A missing local role is a preflight error. There are
no implicit provider retries.

1. **Audit, rule and verify** (`audit-rule-verify.js`, 156 to 227).
   Four direct agent sites, three parallel sites, eight filename hits.
   It combines the review intersection (338 files) with a data-dependent
   second wave. Mock discovery at tick 1 yields two partitions. Audit B
   at 3 and A at 5 disagree about one key. Group by key. Get one ruling
   at 6 and one consequential verification at 8. Expect one disposition,
   identical when the audits settle in reverse order. Also feed one
   unopposed key and expect no ruling. With one cluster, one verification
   and two explicit attempts per stage instance, cap at 10 calls and
   110 ms of waiting. The normal contested fixture uses five calls.
2. **Two-stage section pipeline** (`orbgrand-round.js`, 97 to 102,
   151 to 184 and 231 to 252). Sixteen sections, one pipeline, two
   conditional stages per section, three attempts per stage. There are
   320 pipeline files and 52 named-retry files. Let 14 sections each
   return a scout at 1 and verification at 3. Section 15 returns empty
   at 2, then a scout at 4 and verification at 6. Section 16 returns
   empty at 1, 3 and 5. Expect 15 verified (`shipped`), 0 `held` and
   1 exhausted/null section dropped before verification, no verification
   for section 16 and 34 attempts. Cap at 16 x 2 x 3 = 96 calls and
   1,056 ms of waiting. A verified result is synthetic input to this test.
3. **Review panel and adjudication** (the review stage of
   `topcoat-oracle-m24-build.js`, 243 to 261). Three parallel calls,
   then one conditional adjudication. The narrow panel predicate hits
   12 files. Give C, A and B results at 1, 3 and 4 with one contested
   finding. Adjudicate at 6. Expect input order at the join and a single
   decision. With all three empty, stop as blocked before adjudication.
   Cap at four calls and 44 ms of waiting. Omit build and edit phases.
4. **Context review** (`ctxcat-review.js`, 1042, 1242 and 1286).
   Three parallel sites, 71 filename hits and a mock caller already in
   the corpus. More file preparation makes this a later port. Supply two
   precomputed shards, no optional scouts, one verify batch and space for
   one escalation. Return two duplicate findings at 3 and 1, one verified
   survivor at 5 and a rejection at 7. Expect one unique key before
   verification and no accepted survivor. With the requested role
   available and no fallback, cap at four calls and 44 ms of waiting.
   Repeat with no eligible survivor and require zero escalations.

Compare attempts, skipped branches, final values, failure classification
and bounds. Keep the original and port on identical mock results. Check
permutations of independent replies. The caps here apply to the bounded
fixtures, never to arbitrary inputs of the old scripts.

As controls, the chunk driver uses sequential stages and an explicit
fallback (114 to 122). Projection-first includes bounded rework, memo
lookups and a critic (1133 onward, 1603 onward). A further panel uses
three scouts, three proposal and critique lanes and a final judge
(`affine-lang-design-panel-wf.js`, 89 to 105). None of these three or
the four ranked excerpts needs a same-session follow-up or a first-result
race on the inspected paths. Add separate mock cases for both, including
a late loser, a stream ending in a fault and exhaustion after one turn.

See the [S10 results](PORTS.md) for the executable fixtures, source
references, measured budgets and limits of the comparison.

## Fit to the minimum base

| PLAN group | Need and limit |
|---|---|
| B1 Text | Join prompts and evidence with stable keys. Precompute paths and chunks outside the language. Test whether comparison and append suffice for grouping. |
| B2 Limits | Charge every fallback, concurrent branch and bounded turn. Reject an open-ended search. Do not add a clock or sleep primitive for retries. |
| B3 Prompt and reply | Decode typed reports from final text. Missing provider counts must be representable. The event view is required even when final-only ports discard it. |
| B4 Agent | Replace local role names with input data and a permitted model. Fail closed when a provider cannot enforce the selected mode. |
| B5 Fault | Separate empty or malformed data from refusal, cancellation and timeout. Derive retry decisions by matching results. |
| B6 Task | Derive bounded traversal, panels and pipelines from folds, then and both. Keep first and the turn stream per Q-S1-4 and 8. |
| B7 Dialog | Fuel and a private session support follow-ups. Do not treat a resumed build script as session reuse. |
| B8 Entry | Supply bounded text arguments and an exit record. Keep workspace preparation, HTTP, persistence and publishing outside. |

Unresolved gaps include grouping cost, incremental decoding, overlapping
writes, replay of real events and the cost of internal agent work.
[SPEC section 9](../SPEC.md#9-open-items) gives closure tests. A missing
convenience function is a reason to try a library fold first.

## Repeat the survey

Use a local snapshot. Keep paths and parser output outside version
control. The local S1 evidence directory has `survey.lang`, `callers.lang`,
`survey.yml` and `patterns.yml`. No workflow text is needed in the report.

1. Run fd 10.4.2 with `-H -I -t f --show-errors --color never -j 4 -0 -s`,
   no symlink following. Roots relative to home are `Documents`, `.claude`,
   `.codex`, `.gemini`, `.pi/agent`, `.config/opencode` and `.aider`.
   Use `[.](js|jsx|ts|tsx|mjs|cjs|mts|cts|py|pyw|sh|zsh|bash|fish|ksh|dash)$`.
   Add one `-E` per token below. These exclude repositories' metadata,
   dependencies, generator output, histories and this project.

```text
.git .hg .svn .lake .opam _opam .venv venv virtualenv .tox .mypy_cache
.pytest_cache .pnpm-store .yarn bower_components node_modules vendor vendored
deps _deps third_party third-party external packages-cache site-packages
__pycache__ dist .next .nuxt out build _build target generated .build .cache
cache caches backups file-history history paste-cache **/.claude/projects
.kanon-exec .kanon-replies .kanon-wait .kanon-project .kanon-write sessions
transcripts logs debug telemetry shell-snapshots shell_snapshots .cc-writes
.taint-state .tmp sandbox .Trash .cargo .rustup .gradle .terraform .direnv
.bundle .zig-cache zig-cache zig-out DerivedData coverage .coverage .turbo
node-cache skills-archive parley-lang-work parley-lang *.min.* *.bundle.*
*.d.ts *.d.mts *.d.cts *.pb.js *-lock.* **/.codex/packages/**
**/.claude/plugins/marketplaces/** **/.pi/agent/git/** **/.pi/agent/npm/**
**/.gemini/antigravity-cli/** google-cloud-sdk fixtures fixture __fixtures__
testdata __snapshots__ snapshot-staged .spec-cache .npm .pnpm .vscode-test
.svelte-kit .angular .parcel-cache .godot .output venv-* .venv-*
**/skills/skills **/tn-contracts/lib **/lib/openzeppelin* **/lib/forge-std
**/lib/solmate **/swc/crates/*/tests **/servo/tests/wpt
**/biome/crates/*/tests **/semgrep-wt/tests **/.codex/packages
**/.claude/plugins/marketplaces
```

2. Separately scan extensionless executables with `-t x --size -524289b`
   and `^[^.]+$` under the same exclusions. Require `#!` at byte zero
   and a first line in the first 256 code points containing sh, python,
   node, deno, bun or ts-node. This is a candidate filter only.
3. Drop paths with a `slither-venv` or `venv312` component. Hash bytes
   with `shasum -a 256`. Sort whole records in the C locale then keep
   the first record per digest with `sort -s -u -k1,1`. Prefer the extension
   group when uniting the two sets. Require UTF-8 and at most 1,048,576
   bytes. Apply the following two regular expressions as exclusions, the
   first to all representatives and the second to direct-agent paths only.
   The second drops backups, fragments, generated wrappers, tests, the
   mirrored config and the shared library.

```text
/(?:elm-stuff|__generated__|gen|benches|benchmarks|[.]snapshot|[.]output|[.]rollup[.]cache|[.]parcel-cache|.yarn|[.]gradle|[.]vite|[.]webpack|[.]wrangler|[.]docusaurus|[.]turbo|coverage|__mocks__|[.]git-rewrite|[.]eggs|migrations|[.]pytest_cache|[.]ruff_cache|[.]mypy_cache|libexec|[.]serverless|[.]tox|[.]rbenv|[.]pyenv|[.]env|pyvenv|wheels|bundled|typings)/
(?:/(?:[^/]+-parts|bak|bak-[^/]*|backup[^/]*|impl|stage|scratch|snapshots?|tmp|mutants?|tests?|probes?|verify-tmp|claude-env|[^/]*[.]bak[^/]*|[^/]*_files)/|[.](?:wrapped|generated|compiled|bundle|min)[.]|/pf-lib[.]js$|/negative-control[.])
```

   The S1 run passed unescaped `.yarn` in the first regex above; escape
   it as `[.]yarn` on reruns to match only `.yarn` directories.

4. Use literal, case-insensitive filename matches for the eight names
   above. Separately scan Markdown and TOML up to 1 MiB under
   `.claude/{commands,agents,skills}` and `.codex/{agents,skills}`. Use
   the same hidden, ignored and symlink settings. Exclude node_modules,
   .git, vendor, .cache, build, dist and target. Deduplicate by SHA-256.
5. Parse the scripts with ast-grep 0.51.4 in short report mode. For JS,
   TS and TSX count `call_expression` by the exact function field.
   The direct group requires bare `agent`. Count per path and location,
   then per distinct path. In that group count the operators in the table
   and these exact helper names.

| Predicate | Function field or syntax |
|---|---|
| Review | review, verify, reviewer, finderPrompt, verifyPrompt, auditPrompt, reviewPrompt |
| Retry | retry, tryAgent, retryAgent, withRetry, withRetries |
| Judge | panel, judge, judges.map, panel.map, judgePrompt, votePrompt |
| Session | bare or dotted resumeThread, resume, sendMessage, send_message, continueConversation or session.prompt. Also a pair keyed resume, session, sessionId, session_id, threadId, thread_id, continueSession or agentId under an agent call. |
| File | bare or dotted readFile, writeFile, open or readdir, including Sync forms |
| HTTP | fetch, axios, axios.get, axios.post, http or https get or request |

For wrappers, check JS-family spawn, execFile, exec or execa with optional
Sync, and Python run, Popen, check_output, check_call, call, system, popen,
create_subprocess_exec or create_subprocess_shell. Accept bare or dotted
names and require a whole word codex, claude, agy, pi, gemini, opencode
or aider in the argument source, ignoring case. For Bash check the
literal command name, optionally after a slash. Inspect arguments before
classifying a hit. The broad text search supplements the parser for
extensionless scripts and constructs it misses. Treat both as lower
coverage outside the supported grammars. No survey is part of `make check`.

For the supplementary wrapper check, screen for provider, agent, SDK or
workflow references using `survey.lang` flags A, C, D or W (6,123 files).
Search those files case insensitively for a provider name followed by
one to ten non-word separators on the same line and exec, run, acp,
`--print`, `-p`, `--prompt` or `--mode`. Also include the six JavaScript
filenames from the table other than `pf-lib.js` and `pf-assemble.mjs`.
This produced
211 candidate paths. The local search record gives the literal pattern.
Some batches had no matches, so the aggregate command exited 1 with
empty stderr. Do not count these as 211 prompt wrappers.
