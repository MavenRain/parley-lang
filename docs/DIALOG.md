# Dialogs

A `Dialog` is a pure rule for choosing the next prompt. Only a running
Task owns a session. Two runs of the same rule have separate histories.

## Try a two-turn run

From the repository root, use the [checked example](../test/s8/turns.lang)
and its [offline schedule](../test/s8/two.world). Choose a new output
path if `build/s8-example.mjs` already exists.

```text
make build
build/langc check test/s8/turns.lang
build/langc bounds test/s8/turns.lang twice
build/langc mock test/s8/turns.lang twice test/s8/two.world
build/langc build test/s8/turns.lang --entry twice -o build/s8-example.mjs
build/langc scan test/s8/turns.lang twice build/s8-example.mjs
node --experimental-wasm-jspi build/s8-example.mjs --mock test/s8/two.world
```

The first prompt is `A`. The first final reply is `B`, which becomes
the second prompt. The second final reply is `水🚲`. The mock returns
`exit "水🚲" Success`. The executable writes `水🚲` on stdout and
`P=2 W=20040ms` on stderr. A late fault in the first stream and a
third scheduled turn have no effect. The default without `--mock`
uses an empty schedule. This example requires two assignments, so
the default run reports `MockWorld` and exits 2 with empty stdout.
Neither run calls a provider.

## Guard and observation

```text
def next : Unit -> Reply -> Option (Prod Prompt Unit) :=
  fun s r => some (pair (prompt (text r)) s)
def loop := dialog next unit
def double := converse bot a cap 2 loop
```

The checker infers the seed type `S` and checks the transition at
`S -> Reply -> Option (Prod Prompt S)`. Give an ambiguous seed such
as `[]` a typed binding. `S` must be closed data, as for `watch`.
A value may come from a previous result. A function, Task, stream,
Dialog or a container hiding one of them cannot serve as state.

The checker validates the seed and walks the transition with symbolic
arguments, including when no Task uses the Dialog. It checks again
when substitution produces a Dialog or the result of a step. A
remaining higher operation that blocks a point observation gives
`TASK_BOUND`. This check never opens a provider or computes a whole
sequence of future prompts.

The only observation is `step`. Given a Reply, it applies the transition
once. A `none` stops. A `some (pair p s)` exposes `p` and wraps `s`
with the same transition for a later step. No transition runs just
because a residual Dialog was formed. There is no general recursion,
handle, session inspection or way to read an old stream. See the
[step equation](../SPEC.md#turns-and-dialogs) and
[finite observations](../test/s8/dialog.lang). For example,
`build/langc eval test/s8/dialog.lang secondTurn` prints
`some (prompt "水🚲")`.

## Running a dialog

`converse agent p limits n d` returns a `Task (Result (List Reply) Fault)`.
The fuel must reduce to a natural within the static prompt budget.

- Zero fuel gives `Ok []` without opening, sending or stepping.
- A positive run sends `p` first. Each success appends its final Reply
  to the list. Only if fuel remains does the runner observe `step d r`.
  A stop or exhaustion returns the successful replies in turn order.
- A continuing step supplies the next prompt and residual Dialog on
  the same private session. Only one turn can be active in that session.
- Any turn fault gives the original `Err`, including a fault after a
  prefix of successes. A lost session cannot be replaced. A cancelled
  branch has no successor. Closing a session never starts another turn.

Thus one turn agrees with `ask` followed by mapping success to a
singleton. The [source cases](../test/tasktool.c) compare different
state representations through fuel 64. [Workflow tests](../test/s8/workflow.mjs)
compare generated programs with the same source oracle on both engines.
The `stagger` example uses a Reply as state. Its prompts are `A`,
`水🚲` from the seed and `B` from the first reply. The second reply
cannot replace the prompt chosen from the preceding state.

## Per-turn summaries

`watchDialog agent p limits n d init onEvent onEnd` pairs the same result
with a `List A`. The two handlers and their closed data types have the
same checks as [watch](TASK.md#scoped-observation). Their seed is local
to the observer. It is independent of the guarded state.

1. Start each turn at `init`. Dispatch events once, in the order received.
   Deltas append to provisional text and snapshots replace it. A tool
   notice carries kind and phase. No global delivery order is exposed.
2. Apply `onEnd` once to the last observer state and terminal. The final
   Reply carries its own text and usage. A measured zero differs from a
   missing count. The terminal can instead be a fault.
3. Append that summary to the output list. A fault ends the list there.
   A zero-turn run has no summaries. Plain `converse` discards them.

`build/langc mock test/s8/turns.lang journal test/s8/two.world` shows
three summaries. The example collector prepends each event, so the
events within a summary print newest first. Their counts are four,
one and zero. The zero shows that the previous turn's collector did
not carry over.

## Bounds and ownership

The [static bounds](TASK.md#static-bounds) include all possible turns,
even for an early stop. The runner opens a session at the first turn,
uses a fresh lease for each turn and invalidates that lease at its
boundary. An active session closes on stop, exhaustion, fault, loss of
a race, expiry or host failure. On an interrupted open, a late handle
is closed and its records are discarded. Cleanup has a deadline and
late promise rejections are drained.

[ABI 1](WORKFLOW.md#abi-1) keeps its existing imports. A serial
descriptor declares the turn cap. The workflow verifier bounds the
remaining steps, observer work, returned lists and storage. A program
can pass the source checker as a Task yet fail the stricter workflow
limits when placed in an Entry. The same checks run on affected
[storage updates](STORAGE.md#updates).

Only the tool-free ReadOnly Pi path can keep a provider session across
turns under the [provider contract](PROVIDERS.md#serial-dialogs).
Multi-turn Codex and ACP are refused before dispatch. A sequence of
separate asks still gets fresh sessions. The offline runner can
simulate all three providers.
