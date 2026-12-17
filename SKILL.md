---
name: parley-lang
description: Write, check, format and run bounded Parley prompt workflows offline. Use for a repeatable prompt, typed retries, concurrent reviews, races, private dialogs, Task laws or Entry budgets in .lang files.
---

# Build a bounded prompt workflow

Use the local compiler in this repository. Run `make build` first. For
file or process automation, use errand-lang. For a question in the
current session, answer it directly. See the [decision table](README.md#when-to-use-parley-lang).

1. Pick the observations that matter. Give each reply, fault and exit a
   domain type. Write the laws and mock schedules first. Run the checker
   and confirm the expected failure before filling in the definitions.
   Put related observations under one outer `Path` on a product or list
   when their inputs and assumptions agree. Keep different claims separate.
2. Bound every input, turn and continuation. Handle every `Fault` and
   choose what to do with a losing branch. Count both sides of a race.
3. Check the source and review the static bounds. Fix the first diagnostic
   and rerun. Format into a separate file, review the diff and check again.
   Exercise both success and failure with local worlds.
4. Keep provider access off. Live work needs fresh approval, a prompt cap
   and separate accounting outside the gate. A fixture identity has no
   live authority. See [provider limits](docs/PROVIDERS.md).

## Check the examples

The five blocks below build on one another. The complete [review program](examples/skill/review.lang)
also contains named world values and four laws. Use that file with the
commands below. `make check-agents` checks each block with the preceding
blocks, then compares the complete program with its formatted copy.

```sh
build/langc fmt --check examples/skill/review.lang
build/langc check --json examples/skill/review.lang
```

Expect 39 parsed declarations, 39 typed definitions, four discharged laws
and five entries. The first entry reserves one prompt and 20021 ms. Each
other entry reserves two prompts and 20040 ms. These are upper bounds.
The mock uses virtual time. The launcher also supervises elapsed time
under the [host assumptions](docs/WORKFLOW.md#resource-limits-and-o7).

## 1. Ask once

Allow no input arguments. Give each turn 10 ms, 12 reply bytes, four
bytes per event, four events and 3 ms for cleanup. `ask` returns a task.
`map` converts its result into an exit.

```parley
def bot := Pi "fixture" ReadOnly
def cap := limits (millis 10) (bytes 12) (bytes 4) 4 (millis 3)
def inputs := inputLimits 0 (bytes 0)
def draft := prompt "Draft"
def review := prompt "Review"
def R := Result Reply Fault
def accepted : Reply -> Exit := fun r => exit (text r) Success
def failure := exit "failed" HandledFailure
def onFault : Fault -> Exit := fun _ => failure
def report : R -> Exit := fun r => fold accepted onFault r
def request := ask bot draft cap

-- 1. Return the first reply text or a handled failure.
def one := entry inputs (fun _ => map report request)
```

```sh
build/langc mock examples/skill/review.lang one test/s9/review.world
```

The first reply is `Verify`. A fault gives `exit "failed" HandledFailure`.

## 2. Retry a timeout once

`then` chooses what runs next. Follow the constructor order in
[the domain](domain/domain.lang). Only the second arm issues another
request. It reports that result directly, so a second timeout ends the task.

```parley
-- Fault order is Refused, TimedOut, Over, Limited, Denied, Unavailable, Cancelled, Broken.
def stop := done failure
def retryFault : Fault -> Task Exit := fun f => fold stop (map report request) stop stop stop stop stop (fun _ => stop) f
def after : R -> Task Exit := fun r => fold (fun v => done (accepted v)) retryFault r
def retry := entry inputs (fun _ => then request after)
```

```sh
build/langc mock examples/skill/review.lang retry test/s9/timeout.world
```

The second turn returns `Fixed`. Try `twice.world` for two timeouts
or `denied.world` for an immediate refusal.

## 3. Wait for both branches

Start the draft and review together. Require two successes and keep
the review text. `first p` here projects the first part of a pair.

```parley
def checkWork := ask bot review cap
def joined : Prod R R -> Exit := fun p => fold (fun _ => report (second p)) onFault (first p)
def fanOut := entry inputs (fun _ => map joined (both request checkWork))
```

```sh
build/langc mock examples/skill/review.lang fanOut test/s9/review.world
```

Expect `Checked`. The review finishes first. The workflow still needs
the draft. In `second.world` the review fails.

## 4. Take the first terminal result

With two tasks, `first` races them. A fault can win. The runner settles
the losing branch. For a tie, the smaller occurrence ID wins.

```parley
def race := entry inputs (fun _ => map report (first request checkWork))
```

```sh
build/langc mock examples/skill/review.lang race test/s9/tie.world
```

Expect `Verify`. Compare `review.world` for a faster review and
`second.world` for a faster fault.

## 5. Continue a private dialog

Return the next prompt and state in `some`, or `none` to stop. The
runner owns the session. Here the next prompt is the previous answer
and the fuel is two. Leave the inferred state type out of `dialog`.

```parley
def follow : Unit -> Reply -> Option (Prod Prompt Unit) := fun s r => some (pair (prompt (text r)) s)
def session := dialog follow unit
def takeLast : Reply -> Option Reply -> Option Reply := fun x y => option (some x) (fun _ => y) y
def empty : Option Reply := none
def final : List Reply -> Exit := fun xs => option (exit "empty" HandledFailure) accepted (fold takeLast empty xs)
def showChat : Result (List Reply) Fault -> Exit := fun r => fold final onFault r
def chat := entry inputs (fun _ => map showChat (converse bot draft cap 2 session))
```

```sh
build/langc mock examples/skill/review.lang chat test/s9/review.world
```

The first reply is `Verify` and the last is `Final`. In `lost.world`
the second turn loses the session. Report the fault and stop.

## Check the launcher

Build at a fresh output path, scan it and use an explicit mock world.
The launcher writes `Final` to stdout and `P=2 W=20040ms` to stderr.

```sh
build/langc bounds examples/skill/review.lang chat
build/langc build examples/skill/review.lang --entry chat -o build/review-chat.mjs
build/langc scan examples/skill/review.lang chat build/review-chat.mjs
node --experimental-wasm-jspi build/review-chat.mjs --mock test/s9/review.world
```

See [source tools](docs/TOOLS.md) for the JSON contract, [Tasks](docs/TASK.md)
for world syntax and [dialogs](docs/DIALOG.md) for `watchDialog` and its
private collector.
