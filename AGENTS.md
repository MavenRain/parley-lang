# Working on parley-lang

## Choose a tool

| Task | Use |
|---|---|
| A repeatable prompt with a bounded reply, retry, race or private dialog | parley-lang. Start with the [checked examples](SKILL.md). |
| File, process, text or HTTP automation | errand-lang. Pass bounded values across the workflow boundary. |
| One question in the current session or an action without the required permission | Neither. Answer directly or leave the action undone. |

See the [README table](README.md#when-to-use-parley-lang) for examples.

## Work in this repository

The S2 examples test the Cubical kernel, checked cells and cocells,
the sample and the scalar Wasm target. The S6 workflow target compiles
checked `Entry` definitions to one `NAME.mjs` with embedded Wasm,
a manifest and a fixed JSPI launcher. S7 adds [providers](docs/PROVIDERS.md).
S8 adds [dialogs](docs/DIALOG.md) and [local MCP tools](docs/MCP.md).
S9 adds the [formatter and JSON checker](docs/TOOLS.md).
S10 adds the [mock ports](docs/PORTS.md) and two [rule drafts](docs/RULES.md).
S11 adds the [offline service](docs/SERVICE.md) and [discovery drafts](llms.txt).
S12 adds [offline measurement](docs/MEASUREMENT.md) from a bounded extract.
Use `--mock FILE` for offline checks. Any live test requires separate
approval and a prompt cap. Keep `design/DESIGN.md` byte for byte. Use
plain hyphens in other files. See `docs/PLAN.md` for the S1 rulings and `SPEC.md` for
the open items. The S1 live allowance is closed. Keep the gate offline.

For a changed behavior, write the law, schedule and refusal case first.
Confirm the expected failure, implement the change and run the same checks.
Keep one outer `Path` on the precise product or list for related
observations under the same assumptions. Keep independent claims separate.
Use `fmt` with a separate output file. Check the formatted source and
compare its bounds and mocks before accepting changes.

## Commands at S9

Run these from the repository root. Use the local `build/langc` so that
the examples run with this kit. See `PIN` for the tool versions.

| Command | What to check |
|---|---|
| `make build` | TinyCC builds the compiler and test tools with the pinned SQLite source and local OpenSSL. |
| `build/langc check examples/entries.lang` | The sample checks and prints `ok`. |
| `build/langc fmt test/s9/spelling.lang` | Compare stdout with `test/s9/spelling.golden`. |
| `build/langc fmt --check examples/skill/review.lang` | The checked examples are already canonical. |
| `build/langc check --json examples/skill/review.lang` | Expect 39 parsed, 39 typed, four laws and five Entry budgets. |
| `build/langc check --json test/s9/bad-law.lang` | Expect exit 1, `PATH_END`, a hint, counts 4, 2 and 1, and no entries. |
| `build/langc eval examples/entries.lang addPrice 19 23` | The evaluator prints `42`. |
| `build/langc eval examples/entries.lang addPrice 18446744073709551615 1` | The evaluator prints `none`. |
| `build/langc abi examples/entries.lang` | Check the entry types against [KERNEL](docs/KERNEL.md). |
| `build/langc build examples/entries.lang -o build/entries.wasm` | The compiler writes a sample Wasm module. |
| `make probes` | Verify JSPI on Node and Deno and SQLite with a disposable database. |
| `build/langc --db build/demo.db add test/s3/graph.lang` | Create a disposable graph of five checked definitions. |
| `build/langc --db build/demo.db dependents seed` | Read the reverse closure without source. See [STORAGE](docs/STORAGE.md) for the full CLI. |
| `build/langc why DB_REPAIR` | Read the repair rule and fix hint. |
| `build/langc check test/s4/reply.lang` | Check the laws for optional usage counts and final text. |
| `build/langc eval test/s4/decode.lang tooDeep` | Check the [codec](docs/DATA.md). The result is `Err Review DecodeFault TooLarge`. |
| `build/langc abi test/s4/text.lang` | The only export is `observedBytes nat`. |
| `build/langc check test/s5/paths.lang` | Check the nine [Task cells](docs/TASK.md), their boundaries and congruence. |
| `build/langc bounds test/s5/turns.lang leftRace` | Check the offline bound `P=3 W=20059ms`. |
| `build/langc mock test/s5/turns.lang leftRace test/s5/tie.world` | The first terminal is `Err Reply Fault Denied`. No live prompt is issued. |
| `build/langc build test/s6/workflows.lang --entry lRace -o build/lRace.mjs` | Emit one checked executable for Node and Deno. See [WORKFLOW](docs/WORKFLOW.md). |
| `build/langc scan test/s6/workflows.lang lRace build/lRace.mjs` | Verify the embedded launcher, digest, canonical base64 and decoded Wasm bytes without running JS. |
| `node --experimental-wasm-jspi build/lRace.mjs --mock test/s5/tie.world` | Prints `P=3 W=20059ms` on stderr, `Denied` on stdout and exits 1. |
| `make check-db` | Exercise updates, proof replay, queries and rollback in private directories. |
| `make check-workflow` | Run byte mutation scans and Node and Deno differential schedule checks against the S5 oracle. |
| `build/langc mock test/s8/turns.lang twice test/s8/two.world` | Two turns on one private session give `exit "水🚲" Success`. |
| `build/langc --db PATH mcp` | Serve nine compiler and graph tools on stdio. Use a private database. |
| `make check-providers` | Exercise S7 and S8 adapter and workflow fixtures on both engines, offline without installed SDKs. |
| `make probe-hash`, `make probe-db` | Optional timing comparisons on synthetic and checked inputs. See `probe/CAPABILITY.md`. |
| `make check-agents` | Check syntax round trips, reports, stored graphs, skill examples and mock launchers. |
| `make check-ports` | Check the four bounded mock workflows and their controls. |
| `make check-service` | Compare local HTTP replies with the compiler and graph, and verify all five drafts. |
| `build/langc serve` | Quote test prices over stdio. Only `--fixture` accepts a test proof. Use an explicit private `--db PATH` before `serve` for find. |
| `make check-measure` | Check five laws and reproduce the S11 evidence review and two synthetic reports. |
| `build/measure < probe/s11.measure` | All external totals are unknown. Keep tests and examples outside actual counts. |
| `make check` | Run the complete offline gate before handoff. |

See [TOKENS](docs/TOKENS.md) for the optional local source comparison.
The [funding draft](funding.json) has placeholder values. Keep funding
account-wide. Do not submit the [registry draft](server.json) without
separate user approval. The [plan](docs/PLAN.md#9-slices) lists all slices.

Support [MavenRain on GitHub Sponsors](https://github.com/sponsors/MavenRain).
