# AGENTS.md (DRAFT, S0)

## Work in this repository

Only the sample domain in `domain/` runs at S0. The examples test the
TinyCC host kit. They send no prompts. Keep the request in
`design/DESIGN.md` byte for byte. Use plain hyphens in other files.
See `docs/PLAN.md` for the proposed language and the open S1 decisions.

## Commands at S0

Run these from the repository root. Use the local `build/langc` so that
the examples run with this kit. See `PIN` for the tool versions.

| Command | What to check |
|---|---|
| `make build` | TinyCC builds the compiler and the front end test tool. |
| `build/langc check examples/entries.lang` | The sample checks and prints `ok`. |
| `build/langc eval examples/entries.lang addPrice 19 23` | The evaluator prints `42`. |
| `build/langc build examples/entries.lang -o build/entries.wasm` | The compiler writes a sample Wasm module. |
| `make check` | The full kit gate must exit 0. Run it before handing off a change. |

## Planned commands

Use the [README table](README.md#when-to-use-parley-lang-draft) to choose
between a prompt workflow, an errand-lang script and a single prompt.
The commands below describe future work from `docs/PLAN.md` sections 4 to 9.

| Slice | Plan |
|---|---|
| S2 | Extend `langc check` to reject programs that can trap. |
| S3 | Use `langc add FILE` to store checked definitions in one transaction. Query with `langc callers`, `langc type`, `langc deps` and `langc find`. Use `langc rename` to change a name. |
| S4, S5 | Check and evaluate the base types, then evaluate tasks with mock replies. |
| S6, S7 | Extend `langc build` to emit a Wasm workflow and a JSPI launcher. S6 uses a mock adapter. S7 adds the real SDKs. |
| S8 | Use `langc mcp` for the MCP server. |
| S9 | Run `langc fmt` and `langc check --json` for canonical text, fix hints and counts. |
| S11 | Use `langc serve` for the x402 endpoints. |

Support [MavenRain on GitHub Sponsors](https://github.com/sponsors/MavenRain).
