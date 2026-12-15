# AGENTS.md (DRAFT, S2)

## Work in this repository

The S2 examples test the Cubical kernel, checked cells and cocells,
the sample and the scalar Wasm target. They send no prompts. Keep
`design/DESIGN.md` byte for byte. Use plain hyphens in other files.
See `docs/PLAN.md` for the S1 rulings and `SPEC.md` for the open items.
The S1 live allowance is closed. Keep the gate offline.

## Commands at S2

Run these from the repository root. Use the local `build/langc` so that
the examples run with this kit. See `PIN` for the tool versions.

| Command | What to check |
|---|---|
| `make build` | TinyCC builds the compiler, front end, path and safety test tools. |
| `build/langc check examples/entries.lang` | The sample checks and prints `ok`. |
| `build/langc eval examples/entries.lang addPrice 19 23` | The evaluator prints `42`. |
| `build/langc eval examples/entries.lang addPrice 18446744073709551615 1` | The evaluator prints `none`. |
| `build/langc abi examples/entries.lang` | Check the entry types against [KERNEL](docs/KERNEL.md). |
| `build/langc build examples/entries.lang -o build/entries.wasm` | The compiler writes a sample Wasm module. |
| `make probes` | Verify JSPI on Node and Deno and SQLite with a disposable database. |
| `make probe-hash` | Optional local timing comparison. See `probe/CAPABILITY.md`. |
| `make check` | The offline probes and S2 gate must exit 0. Run before handoff. |

## Planned commands

Use the [README table](README.md#when-to-use-parley-lang-draft) to choose
between a prompt workflow, an errand-lang script and a single prompt.
The commands below describe future work from `docs/PLAN.md` sections 2 to 9.

| Slice | Plan |
|---|---|
| S3 | Use `langc add FILE` to store checked definitions in one transaction. Query with `langc callers`, `langc type`, `langc dependents`, `langc find` and `langc why CODE`. Use `langc rename` to change a name. |
| S4, S5 | Check and evaluate the base types, then evaluate tasks with mock replies. |
| S6, S7 | Extend `langc build` to emit one `NAME.mjs` with embedded Wasm and a JSPI launcher for Node and Deno. Use mocks in S6. Add the SDKs in S7. |
| S8 | Use `langc mcp` for the MCP server. |
| S9 | Run `langc fmt` and `langc check --json` for canonical text, fix hints, counts and static prompt and wall-time bounds. |
| S11 | Use `langc serve` for the x402 endpoints. |

Support [MavenRain on GitHub Sponsors](https://github.com/sponsors/MavenRain).
