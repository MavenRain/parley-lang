# AGENTS.md (DRAFT, S3)

## Work in this repository

The S2 examples test the Cubical kernel, checked cells and cocells,
the sample and the scalar Wasm target. They send no prompts. Keep
`design/DESIGN.md` byte for byte. Use plain hyphens in other files.
See `docs/PLAN.md` for the S1 rulings and `SPEC.md` for the open items.
The S1 live allowance is closed. Keep the gate offline.

## Commands at S3

Run these from the repository root. Use the local `build/langc` so that
the examples run with this kit. See `PIN` for the tool versions.

| Command | What to check |
|---|---|
| `make build` | TinyCC builds the compiler and test tools with the pinned SQLite source and local OpenSSL. |
| `build/langc check examples/entries.lang` | The sample checks and prints `ok`. |
| `build/langc eval examples/entries.lang addPrice 19 23` | The evaluator prints `42`. |
| `build/langc eval examples/entries.lang addPrice 18446744073709551615 1` | The evaluator prints `none`. |
| `build/langc abi examples/entries.lang` | Check the entry types against [KERNEL](docs/KERNEL.md). |
| `build/langc build examples/entries.lang -o build/entries.wasm` | The compiler writes a sample Wasm module. |
| `make probes` | Verify JSPI on Node and Deno and SQLite with a disposable database. |
| `build/langc --db build/demo.db add test/s3/graph.lang` | Create a disposable graph of five checked definitions. |
| `build/langc --db build/demo.db dependents seed` | Read the reverse closure without source. See [STORAGE](docs/STORAGE.md) for the full CLI. |
| `build/langc why DB_REPAIR` | Read the repair rule and fix hint. |
| `make check-db` | Exercise updates, proof replay, queries and rollback in private directories. |
| `make probe-hash`, `make probe-db` | Optional timing comparisons on synthetic and checked inputs. See `probe/CAPABILITY.md`. |
| `make check` | The offline S1 probes, S2 gate and S3 tests must exit 0. Run before handoff. |

## Planned commands

Use the [README table](README.md#when-to-use-parley-lang-draft) to choose
between a prompt workflow, an errand-lang script and a single prompt.
The commands below describe future work from `docs/PLAN.md` sections 2 to 9.

| Slice | Plan |
|---|---|
| S4, S5 | Check and evaluate the base types, then evaluate tasks with mock replies. |
| S6, S7 | Extend `langc build` to emit one `NAME.mjs` with embedded Wasm and a JSPI launcher for Node and Deno. Use mocks in S6. Add the SDKs in S7. |
| S8 | Use `langc mcp` for the MCP server. |
| S9 | Run `langc fmt` and `langc check --json` for canonical text, fix hints, counts and static prompt and wall-time bounds. |
| S11 | Use `langc serve` for the x402 endpoints. |

Support [MavenRain on GitHub Sponsors](https://github.com/sponsors/MavenRain).
