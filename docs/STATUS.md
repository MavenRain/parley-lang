# parley-lang status

S1, 2026-12-13. The [specification](../SPEC.md) and local probes are
in place. The language is still at the TinyCC Wasm kit stage. See the
[plan](PLAN.md#9-slices) for the approved order.

## Implemented

- The sample checks, evaluates and builds first-order Wasm entries.
  The [host matrix](../formers/tcc-wasm.md) covers F1 to F15.
- The offline JSPI test exercises the missing-API path on default Node
  and suspension on flagged Node and default Deno. The SQLite test builds
  the pinned source and checks a disposable database. See
  [validation](VALIDATION.md).
- The [survey](CORPUS.md) identifies possible S10 ports. The
  [capability report](../probe/CAPABILITY.md) records the separate SDK
  observations and the choice of SHA-384 for definition keys.

## Remaining M0 work

1. S2 ports the Cubical kernel and R1 checks from the recorded source.
   Close the trap cases before claiming safe execution.
2. S3 implements the checked database, change transactions and queries.
3. S4 implements the prompt data, limits, error sums and decoding.

## Known limits

The sample has active kit trap and fuel limits: arithmetic overflow
(`EVAL_OVERFLOW` and Wasm trap), invalid `Flag` inputs (> 1) trapping at
Wasm exports (`EVAL_ARGS` in `langc eval`), `memory.grow` exhaustion
trapping past 1 GiB in Wasm (and 1 GiB arena `OOM` in `langc`), and a
20,000,000-step `EVAL_FUEL` limit in `langc eval` versus unbounded loop
execution in Wasm. See [host README](host/README.md) and
[host CAPABILITY](host/CAPABILITY.md) for full host depth, nesting and
size limits. It cannot execute prompts. Branching runtime trees and
runtime closures meet host refusals. The one-file launcher, adapters and
agent commands remain future work. The ACP and Pi live probes were
blocked. No S1 live allowance remains.

## Internal boundaries

`src/front` parses, checks, evaluates and lowers the sample.
`domain/domain.lang` defines the trusted sample data. Programs cannot
supply the domain or postulate axioms. `src/wasm.c` writes the module.
`test` checks refusals, lowering and differential execution.
`probe` contains stand-alone experiments. The archive under `vendor`
contains unmodified SQLite source for offline use. Only the probe links
SQLite at this stage.
