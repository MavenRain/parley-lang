# Kernel and scalar execution

The unit of admission is the full source file with its embedded domain.
`build/langc check FILE` checks every declaration, proves each scalar
entry safe and checks each workflow `Entry` against the S6 resource and
demand envelope. It derives the [S5 Task bounds](TASK.md#static-bounds)
before running `eval`, `bounds`, `mock`, `ir`, `abi`, `scan` or `build`.
Checking a library does not make every library value an executable.
S3 adds [storage](STORAGE.md). S4 adds [checked data](DATA.md).
S5 adds [Task path cells and their offline interpretation](TASK.md).
S6 adds [one embedded Wasm and JSPI executable](WORKFLOW.md) for a
checked `Entry`, keeping the scalar Wasm ABI separate and intact.

## Port record

Q-S1-11 selects errand-lang commit
`6e2f63ef95ab55cdcb1518089db327af6e8160a0`, tree
`921783a06b5ea5deeef700260e11a97076ee885f`. The source and tests were
read from that commit. Both license files match this repository.
The port retains copyright 2026 Onyeka Obi and the choice of
[MIT](../LICENSE-MIT) or [Apache-2.0](../LICENSE-APACHE).

| Source at the pin | Use here |
|---|---|
| `src/front/lexer.c`, `lexer.h`, `ast.h`, `parser.c`, `parser.h` | Keep the kit scanner and source locations. Add interval tokens, face systems, paths and the selected declaration and term forms. Only generated text may use private dotted names. |
| `src/front/base.c`, `base.h`, `core.h` | Use checked arena allocation and diagnostics. Keep terms with de Bruijn indices, values with levels, closures, faces, constructor metadata and neutral operations. |
| `src/front/check.c`, `check.h` | Port bidirectional checking, including `PATH_END`, `RULE_GLUE`, formation, eliminators and arithmetic witnesses. Restrict the source language and strengthen R3. Split out `entry.c`. |
| `src/front/eval.c` | Port normalization, conversion, quotation, face restriction and Kan operations. Delay unused arguments, projections and literal endpoints. Keep resource checks. |
| `domain/domain.lang` | Bring over transport, substitution, path composition, equivalence and univalence definitions. Add sample arithmetic helpers. See [domain](../domain/README.md). |
| `src/front/lower.c` and its generated dependencies | Trace evidence and erasure. Adapt the kit lowering to the checked values and scalar IR. Extend the existing `src/wasm.c` writer. |
| `test/pathtool.c`, `test/fronttool.c`, `test/check`, `test/ub` | Adapt the path replay tool. Keep domain and name regressions, add source mutants and translate relevant arithmetic and bounds hazards into IR and module checks. |

The pinned C target tests helped identify partial operations. The
Script effects, C backend, storage and hash implementations stay out
of this kernel. `src/verify.c`, `src/interpret.c` and `src/scan.c`
check the parley-lang IR and its Wasm encoding.

## Checking and computation

**Formation.** Declarations use earlier checked names. Axioms, forward
and recursive references, `def rec`, raw program `family` declarations,
duplicate names, unsupported arities and type errors fail. Source levels
are `Type 0` and `Type 1`, with no cumulativity. The checker verifies
the types of Pi and Sigma domains and codomains in their contexts.
`Fin n` has elements below `n`. Literals require a known bound. A
`Nat` is never an unchecked cast to a finite index.

**Inference and storage.** An ordinary declaration may use
`def seed := 1` when its body determines a type. Checked forms such
as `refl` still need an expected type. Storage uses the same checker
on the submitted batch and restores checked dependencies from Core.
It records value reads during checking, including reads for type
conversion, and retains enough syntax to replay path endpoints.
Both paths call `lower_definition` and `ir_verify` on scalar entries.
Only the file commands emit or run code.

**Data.** A Text literal carries immutable UTF-8 bytes and a byte count.
Conversion uses the full span, including embedded zeroes. Transport and
composition use the discrete rules. The checker proves append capacity,
validates every Limits, InputLimits and Agent construction and checks all arms of a
decoder target. `pure`, `map` and `bind` for Result elaborate to checked
definitions. The evaluator can normalize these terms before lowering.
An open text or decode operation left in a scalar entry fails with
`REFUSE_RESIDUAL`. No text pointer, constructor or decoder crosses the ABI.

**Conversion.** Evaluation opens binders with fresh levels and compares
normal forms. Computation includes beta, projections, cases, primitive
operations, structural folds and path application. Functions and paths
compare at fresh arguments. Product and Sigma eta compare a pair with
the projections of a neutral. Path types compare the line and both
endpoints. Systems compare equal branches by mutual coverage. A
variable can leave an operation neutral. For instance, transport in
`examples/equality.lang` can remain open at a variable family. It
computes when specialized at Nat and Lot.

**Paths and faces.** `I` binds an interval variable. The endpoints are
`i0` and `i1`. Reversal, meet and join form interval expressions. The
checker restricts a context to each face and checks branches on every
overlap. `Path A x y` (also spelled `Eq`) uses a constant line.
`PathP L x y` requires endpoints in the two endpoint types of `L`.
An interval abstraction checks at a fresh variable and at both ends.
A wrong endpoint gives `PATH_END`. Path application computes by
substitution and returns the specified endpoint even for a neutral
path. `refl` needs convertible endpoints. Use `sym`, `cong`,
`funExt` and the checked prelude for derived paths.

**Kan operations.** Transport `transp L phi u` takes the base at zero
to the type at one. The line must be constant on the stated face.
Homogeneous composition `hcomp A phi walls cap` checks face coverage,
agreement on overlaps and agreement at zero with the cap. On a true
face it returns the wall at one. Transport and composition compute
by the structure of the type. Some neutral and higher compositions
stay formal. `Glue A phi sys` uses small types with an equivalence
to `A` on each face. A glued element must agree with its base under
those maps. Restriction selects the face type and element. Ungluing
returns the base or uses the face equivalence. See the nonidentity
transport in `test/s2/ua-swap.lang` and the replay cases in
`test/pathtool.c`.

## R3 and termination

- A program may declare `cell` signatures. Type parameters are uniform.
  Each has exactly one generator with that parameter as its only field.
  Other fields may be data, direct recursive occurrences, strictly
  positive function fields ending in the family, or checked paths.
  A continuation domain may depend on earlier data, never on a
  generator type or the recursive family. The checker rejects nested
  recursion, negative occurrences, changed parameters and type indices.
  An indexed constructor states its result and checks the indices in
  order. Higher kinds cannot enter through an arbitrary function
  parameter. Type constructor aliases must normalize to an admitted
  signature at its parameters or the identity.
- Point fields precede one or two interval fields on a path or square
  constructor. Its system must cover the boundary and agree at the
  intersections. A constructor on a face reduces to that boundary.
  `fold` takes cases in declaration order. Recursive arguments supply
  their folded results. `elim` uses a motive over indices and the
  scrutinee, with induction hypotheses for recursive fields. A function
  field supplies pointwise recursive results. Path and square cases
  must agree with the images of the boundary. The gate checks both
  a coherent eliminator and mismatched images.
- A `cocell` has one uniform type parameter, one observation of that
  type and cofields returning the same cocell, optionally after a
  closed label. It elaborates to a function on finite positions.
  The corecursor takes a state type, observation, step functions and
  a seed. A destructor extends the walk or reads the current observation.
  A structural fold consumes the finite walk. The generated bisimulation
  proof uses induction on positions and function extensionality.
  All generated definitions recheck. No unguarded corecursion is exposed.
- The built-in [Dialog](DIALOG.md) packages a transition and a seed of
  closed data type. A step on a Reply reduces to an Option map. Only
  the successful arm wraps the residual state. A neutral transition
  retains the map, so the same equation computes under binders. An
  observation never unfolds the rest of the dialog.
- Ordinary recursion is unavailable. Folds consume structure, List
  unfold consumes a limit and cocell observations take finite walks.
  The source evaluator delays unused computations. At lowering, a
  residual closure, a branching runtime fold or an unsupported higher
  operation causes a refusal. [The host matrix](../formers/tcc-wasm.md)
  gives the precise examples and limits for O1.

## E-1. Scalar ABI and erasure

Run `build/langc abi FILE` to list the exports. Each line gives the
name, result and parameter types. The module stores the same text in
its `parley.abi` section. S2 recognizes a program definition with up
to 16 parameters, each Nat, Flag or Fin with a positive constant bound,
returning Nat, Flag or Option of either. Other definitions are checked
library values. `eval` with no arguments can print their normal forms.
A non-entry takes no host arguments. No library definition supplies
an import, an axiom or a new primitive.

- Each parameter is an i64 word. The CLI and `test/run-wasm.mjs`
  require 1 to 20 decimal digits in the unsigned 64-bit range. A Flag
  is 0 or 1. A finite input is strictly below its bound. The host
  validates the module, ABI and whole batch before the first call.
  An invalid request fails with `HOST_ARGS`. The exports also return
  early on an invalid bounded word, before the body can use it.
- Plain results use one i64. Optional results use two i64 words, first
  a presence bit, then a payload. Absence is exactly `(0, 0)`. The CLI
  and host print `none` or the unsigned decimal value. A host trap
  fails the run. The fixed host is for compiler-produced S2 modules.
- `natAdd x y w` and `natMul x y w` require `AddFits x y` or
  `MulFits x y`. The literal proof `fits` checks the normalized
  operands. For unknown operands use `addFits` or `mulFits` and
  eliminate the Option. The verifier checks the actual guard, operation
  and operand identities before erasing dynamic evidence. Equal ranges
  of two different arguments cannot substitute for that check.
- `natDiv` and `natMod` require a `NonZero Nat`. A nonzero literal
  checks directly. `nonZero d` returns an Option and the successful
  witness retains the divisor. The zero case is chosen by the caller.
  `natSub` floors at zero. Finite addition and negation use bounded
  subtraction, even for a modulus of 18446744073709551615.
- `src/front/lower.c` specializes on fresh variables. Types and
  proof-only paths erase after checking. Computational transport,
  observed indices and arithmetic dependencies must reduce or reach
  the verified IR. A residual higher computation fails. Each field
  carries a word and a demand flag. Projection reads the selected
  field. Branches and absent payloads stay guarded. The checker
  requires a zero final demand on every path. It rejects a possible
  demanded error even if the result type would erase its proof.
  Compare `test/ir/proof-trap.lang`, `test/s2/erased-error.lang`
  and the `lazy` cases.

## E-2. Checking the executable

1. `src/verify.c` checks the IR tree, including dead branches. It
   bounds locals, control frames and operands, including scratch work.
   It refuses explicit traps, malformed statements and attempts to
   modify a loop counter. Each entry has one final return.
2. For loop-free code the checker propagates unsigned intervals, exact
   constants and sets of immutable allocations. It joins branch results
   conservatively and refines the tested pointer after a tag case.
   Loads must fit every possible block. A field can hold a word or a
   pointer. Demand flags, conditionals and Flag results must be in
   range. An optional return is checked in each arm before joining.
3. For code with loops the checker examines every combination of
   finite inputs and follows the counters through the IR. A spine
   walk must reach its end. Unbounded Nat parameters, unknown branch
   or iteration bounds, excessive work and insufficient memory cause
   refusal. This is intentionally conservative. A large input type can
   cause refusal even if a particular call would be safe.
4. `src/interpret.c` runs the proved IR with fixed local and word
   arrays. It checks inputs, arithmetic, bounds and demands. A failure
   of a proved operation is an internal error and a nonzero exit.
   The independent gate oracle normalizes the original checked source.
5. `src/wasm.c` emits first-order Wasm. A private cursor starts at zero
   on every call. Allocation advances it by eight bytes per proved word.
   All fields are initialized before use. Only bounded addresses and
   indices narrow to i32. The switch checks the full unsigned index
   before selecting the table index. The default exits the switch and
   the proof excludes that edge. Folds use decreasing loops. There are
   no calls. Addition tests against MAX minus the other operand before
   adding. Multiplication tests the quotient bound. Every unsigned
   division and remainder also selects a nonzero divisor in the code.
6. `src/scan.c` independently parses the buffered bytes and requires
   the instruction sequence for the proved IR. It checks section order
   and lengths, immediates, function types, ABI text, memory limits,
   globals, names, exports, locals, branch depths, table defaults,
   memory offsets, arithmetic checks and complete consumption.
   Extra imports, exports, tables, start functions, data and unrecognized
   instructions fail. This excludes `unreachable`, `call_indirect` and
   `memory.grow`. No bytes are written until the scan passes. The gate
   also validates, disassembles and executes the modules.

## Limits

| Resource | Bound |
|---|---|
| Compiler input and arena | 1 MiB of source per program and a 1 GiB compiler arena |
| Text and decoding | 65536 bytes per Text. Decoder input at most 8192 bytes. See [checked data](DATA.md) for depth, node, signature and output limits. |
| Parser, checker, source evaluator | Depth limits of 1000, 2000 and 2000 respectively. Evaluation fuel is 20,000,000 steps. Compiler limits can refuse normalization. |
| Finite case fallback | At most 4096 enumerated cases per declaration if symbolic checking fails. A runtime switch can have 1 to 64 arms. |
| Loop proofs | At most 4096 input combinations, 8192 iterations per loop and 200,000 work steps per input. All inputs together have 3,200,000 work steps. |
| Verifier | 64 MiB arena per input. At most 200,000 structural checks per entry. |
| Wasm locals and stack | At most 1024 IR locals including parameters, plus three scratch locals. Conservative bound of 128 for operands and nested control frames. |
| Wasm bytes and memory | At most 16 MiB per module. One private 64 KiB page with equal minimum and maximum, or 8192 eight-byte words. |

These limits apply to the current subset on the [pinned host](../PIN).
They do not guarantee that the host can allocate resources or survive
external interruption. A future extension must prove its own new
operations. See [STATUS](STATUS.md) for E-3 to E-11.
