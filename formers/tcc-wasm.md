# TinyCC Wasm realization at S2

[FORMERS](FORMERS.md) records the upstream laws and kit matrix. This
page describes parley-lang. Each scalar entry must pass the [safety
checks](../docs/KERNEL.md) for all inputs. A library can have no exports.

| ID | What works | Example or limit |
|---|---|---|
| F1 | Products, pairs, projections and eta | `examples/formers.lang`, `test/s2/tuple.lang` |
| F2 | Sums, injections and case analysis | `examples/laws.lang`, `examples/formers.lang` |
| F3 | Option, case analysis and optional scalar results | `examples/entries.lang`, `test/s2/prices.lang` |
| F4 | List constructors and bounded walks | `examples/inventory.lang`, `test/ir/spine.lang` |
| F5 | Pure, map and bind on Option, Sum E and List | `examples/monad.lang`. Task belongs to S5. |
| F6 | Structural folds of Nat, List and families, including path cases. Closed trees can normalize. | `examples/cells.lang`. `test/ir/tree.lang` gives `REFUSE_RUNTIME_TREE` for a branching runtime fold. |
| F7 | Step-limited List unfold and finite cocell observations | `test/ir/spine.lang`, `test/s2/labelled.lang`. Unproved loop bounds give `REFUSE_LOOP`. |
| F8 | Option and List filtering | `examples/monad.lang`, `test/ir/spine.lang` |
| F9 | Function application, eta and specialization | `test/s2/fun-cell.lang`. `test/ir/closure.lang` and `test/s2/fun-runtime.lang` give `REFUSE_RUNTIME_CLOSURE`. |
| F10 | Dependent functions, types, indices and elimination motives | `examples/functions.lang`, `test/s2/elim.lang`. Dependent inputs outside the scalar ABI stay in the library. |
| F11 | Sigma, witness, payload and eta | `examples/sigma.lang`, `test/pathtool.c` |
| F12 | Path, PathP, reflexivity, symmetry, transitivity, interval application and endpoints | `examples/cubical.lang`. The endpoint and coherence mutants fail `PATH_END`. |
| F13 | Congruence, transport, composition and Glue | `test/s2/ua-swap.lang` exchanges a pair. Residual higher operations give `REFUSE_RESIDUAL`. |
| F14 | Type 0 and Type 1 without cumulativity | `examples/universes.lang`, `test/s2/cumulative.lang`, `test/s2/universe-high.lang` |
| F15 | Uniform parameters, indexed constructor results, data-dependent labels and Fin | `Ticket` in `examples/cells.lang`, `test/s2/indexed-label.lang`, `test/s2/fin-wide.lang`. Wrong indices and forged casts fail. |

A first-order fold over a spine uses a loop. Executable loops require
a finite input product and a bound on each walk. Eliminator cases must
agree on every constructor boundary. Retain index values used by the
computation and discharge safety conditions before dropping evidence.
See `src/front/check.c`, `src/front/eval.c`, `src/front/lower.c` and
`src/verify.c`.
