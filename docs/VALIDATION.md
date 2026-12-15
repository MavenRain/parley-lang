# Validation

Run `make check` from the repository root using [PIN](../PIN).
The gate is offline. It uses no prompts, registry or user database.

## S2 on AArch64 Darwin

TinyCC builds the CLI and four C test programs. Clang checks the
sources. The S1 probes below still run. See [KERNEL](KERNEL.md)
for the rules, proof limits and source of the port.

| Check | Observed |
|---|---:|
| Examples and focused positive programs | 13 + 52 |
| Parse, check, focused and runtime representation refusals | 9 + 19 + 71 + 2 |
| Fixed evaluation vectors | 51 |
| Invalid host requests refused | 17 |
| Proof, layout and module controls | 116 |
| Program modules validated and disassembled | 68 |
| Branch tables, loops and memory accesses | 124, 57, 1285 |
| Unsigned divisions and remainders with a nonzero guard | 8 |
| Source and IR comparisons | 2230 |
| Wasm comparisons with Node and Deno | 4460 |
| Mismatches and traps in accepted programs | 0 |

`build/fronttool` checks synthetic domain-declaration and kernel regressions
(`test/fronttool.c`), while `build/langc` and `build/gate` check the embedded
`domain/domain.lang` (`build/domain.c`) before every program. `build/pathtool`
checks paths, conversion and normalization. `test/gate.c` runs each
negative program through the CLI and checks the expected diagnostic
and absence of a module. The refusal lists are in `test/parse`,
`test/check` and `test/s2`. The two runtime refusals are the branching
tree and closure in `test/ir`.

The gate validates program modules with `wasm-validate`, checks
headers and instructions with `wasm-objdump` and runs the same inputs
in both engines. The input grid includes the largest unsigned word.
The old unchecked addition in `test/s2/original.lang` must fail.
The new `addPrice 18446744073709551615 1` must return `none`.
A matching trap fails. A deliberately trapping control checks this
failure and detects a call before validation of the whole input batch.

`test/safetytool.c` pairs admitted IR with malformed variants and
changes bytes in otherwise accepted modules. It tests evidence,
divisors, indices, defaults, projections, allocation and stack bounds.
An extra boundary module runs at the word, operand and local limits.
The gate excludes these controls from the program comparison totals.
The tests check the implementation of the proof. The proof covers
inputs beyond those in the execution grid.

## S1 baseline

The S1 gate exited 0 on AArch64 Darwin on 2026-12-13. It used the kit from
`parley-lang` S0 commit `023e320782feb937a7f849515d99d83d17032f4d`
(seeded from `lang-template` `tcc-wasm` at `5265a2a`) and the offline
probes below.

| Check | Observed |
|---|---:|
| Examples | 10 checked, 0 failed |
| Parse refusals | 9 |
| Check refusals | 19 |
| Evaluations | 32 |
| IR lowerings | 10 |
| Valid Wasm modules | 13 |
| Differential cases | 813, 0 mismatches |

The old `test/gate.sh`, `test/review.sh` and `build/fronttool` passed.
Counts overlap. The kit counted a pair of traps as agreement. The
overflow example printed `trap` and exited 0 in both runs.

## Offline probes

- `make probe-jspi` compiles one WAT fixture. Both APIs were absent
  on default Node v23.10.0. With `--experimental-wasm-jspi` Node
  suspended and resumed with 42. Deno 2.9.8 did the same by default.
- `make probe-sqlite` verifies the archive digest. SQLite 3.54.1
  preserved 42 after commit and reopen. A second reader saw 42 while
  the writer saw 43. Invalid keys and a foreign key violation failed.
  Rollback and reopen restored one row. A bad open gave code 14.
- `make probe-hash` is an optional benchmark. Timings and SDK checks
  stay outside the gate. [CAPABILITY](../probe/CAPABILITY.md) lists
  commands, versions, results and remaining checks.
