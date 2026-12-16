# Embedded domain

`make build` runs TinyCC on `gen/embed.c` to embed `domain/domain.lang`
in `build/domain.c`. The checker loads this text before the program.
The program cannot replace it, shadow a name or declare a raw `family`.
Use `cell` and `cocell` under the [formation rules](../docs/KERNEL.md).

## Checked prelude

- `transport`, `subst` and `trans` compute by transport and composition.
  `isContr`, `fiber`, `isEquiv` and `Equiv` describe equivalences. The
  checker uses that definition of `Equiv` for `Glue`. `idEquiv` and `ua`
  provide checked terms. See `test/s2/ua-swap.lang` for a nonidentity use.
- `tryAdd` and `tryMul` use a witness from the successful arm of a check.
  Their result is `Option Nat`. `none` means the result would exceed
  18446744073709551615. The sample's `capAdd` and `capMul` explicitly
  use `orMax` to choose that upper limit on failure. This policy belongs
  to the examples. The primitives require evidence at every use.

## Workflow data

The [S4 data](../docs/DATA.md) follow the sample so that the stored
domain ordinals keep their format 1 meanings. `Text` is a kernel type.
The carrier `Result A E`, the unit wrappers, records and tag sets are
checked cells. `pureResult`, `mapResult`, `bindResult`, `model`,
`permission`, `reservedSlots` and `reservedBytes` are checked definitions.
The Limits rule proves that the multiplication in `reservedBytes`
cannot saturate. A separate terminal allowance remains when the
number of events is zero.

## Tasks and entries

The [S5 declarations](../docs/TASK.md) follow the S4 declarations.
`askTask` chooses the unit observer for `watch`. `mapTask` uses `then`
and `done`. Nine checked functions ending in `Faces` supply the two
boundaries of the corresponding primitive Task paths. `InputLimits`,
`ExitStatus`, `Exit` and `Entry` are checked cells. The runner keeps the
turn cursor private. It never enters the domain as a value.

## Sample families

| Family | Example |
|---|---|
| `Color` | A fold over red, green and blue in `examples/algebra.lang`. |
| `Item` | A record with three fields in `examples/inventory.lang`. |
| `Stack` | A spine with one recursive field in `test/ir/spine.lang`. |
| `Tree` | Two recursive fields. A closed tree can normalize. The runtime fold in `test/ir/tree.lang` is refused. |
| `Lot (size : Nat)` | A uniform parameter distinguishes `Lot 3` from `Lot 4`. Compare the result index in `Ticket` in `examples/cells.lang`. |

The sample operations are `lineTotal`, `isRed`, `total`, `redTotal`
and `depth`. The gate checks the examples and their refusal cases on
every change.
