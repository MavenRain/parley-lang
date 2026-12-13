# Validation

2026-12-13. Run `make check` from the repository root using [PIN](../PIN).
The S1 gate exited 0 on AArch64 Darwin. It uses the kit from
`parley-lang` S0 commit `023e320782feb937a7f849515d99d83d17032f4d`
(seeded from `lang-template` `tcc-wasm` at `5265a2a`) and the offline
probes below.
It does not send prompts, contact a registry or use a user database.

## Kit

| Check | Observed |
|---|---:|
| Examples | 10 checked, 0 failed |
| Parse refusals | 9 |
| Check refusals | 19 |
| Evaluations | 32 |
| IR lowerings | 10 |
| Valid Wasm modules | 13 |
| Differential cases | 813, 0 mismatches |

`test/gate.sh` reported zero failures. `test/review.sh` and
`build/fronttool` passed. Counts overlap. Agreement includes cases
where both paths trap. This is the baseline for S2.

## S1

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
