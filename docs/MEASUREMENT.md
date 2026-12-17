# Measuring agent use

**External agent traffic, settled payments and adoption are unknown.**
The S11 review covers 2026-12-17 from 07:48 UTC inclusive to 11:35 UTC
exclusive. The start is the recorded S11 baseline check. The cutoff
precedes S12. This is an evidence review, with no continuous monitoring.

| Measure | Evidence needed for this period | Total |
|---|---|---|
| Inbound attempts and distinct requests | An authorized record of requests attributed to agents | Unknown |
| Settled payments | An authorized record of confirmed payments for Parley use | Unknown |
| Active projects | Confirmed use of a Parley workflow in external project work | Unknown |

## What we can verify

The [review input](../probe/s11.measure) records three missing sources.
S11 collected no analytics. No outside request record, settlement record
or project confirmations were supplied. The zero in `end 0` counts
input rows. It says nothing about the number of events in the world.

The reviewed S11 commit was `b505ce0640be60e017c3fbf00f151c5363d4687f`.
The [S11 gate results](VALIDATION.md#s11-on-aarch64-darwin), [service
vectors](../test/s11/vectors.h) and [wire contract](SERVICE.md) describe
the evidence that does exist. Run `make check-service` to repeat the
local experiment. It produced 158 test replies, including 45 quotes,
27 successes and 86 other refusals. **That run made zero payments and
sent zero live prompts.** All 35 CLI calls were tests too.

The default service quotes or refuses. A 402 offers a price or explains
a refusal. A 200 requires a public test fixture. Only a 200 carries a
fixture receipt. The strings `fixture:check`, `fixture:find` and
`fixture:bounds` repeat by route. They identify neither a payment nor a
request, person or project. The examples use 2, 1 and 3 test cents in
that order. They transfer nothing.

The local MCP and HTTP tools have no audience counter. A stdio frame
does not establish who sent it. The five [discovery drafts](../llms.txt),
test calls, builds, ports and passing laws do not show external use.
Outbound provider prompts, mock attempts, static P and W, provider
usage and [source tokens](TOKENS.md) are separate quantities. The one
historical S1 Codex probe also falls outside this window.

## Reproduce the reports

Run each command from the checkout. No SDK, account, graph, clock,
network or tokenizer is needed by the counter.

```text
make check-measure
build/measure < probe/s11.measure
build/measure < test/s12/mixed.measure
build/measure < test/s12/coverage.measure
```

The first command builds with TinyCC, checks the [five Parley
laws](../test/s12/counts.lang) and runs the [C tests](../test/measuretool.c).
It runs under `make check` too. The tests compare two runs of each
input byte for byte with the expected reports below.

| Input and expected output | Attempts | Requests | Settlements | Projects |
|---|---:|---:|---:|---:|
| [S11 review](../test/s12/s11.golden) | Unknown | Unknown | Unknown | Unknown |
| [Mixed fixture](../test/s12/mixed.golden) | 3 | 2 | 1 | 2 |
| [Coverage fixture](../test/s12/coverage.golden) | 2 seen, total unknown | 1 seen, total unknown | 0 | Unknown |

Both fixture rows are synthetic. Never add their numbers to a review.
In the [mixed input](../test/s12/mixed.measure), lines 6 and 13 start
distinct requests. Line 7 copies line 6. Line 8 is a separate attempt
for the request on line 6. Only line 19 represents a simulated settlement.
Lines 24 and 29 establish two projects. Line 26 repeats the first project.
In the [coverage input](../test/s12/coverage.measure) the only payment
row is a receipt. Complete coverage makes the resulting zero meaningful.

## Input and evidence rules

[The counter](../probe/measure.c) reads one normalized extract on stdin.
It does no collection. Keep raw records and any mapping outside the
checkout. Use only authorized, non-sensitive evidence. Never supply
names, account or device IDs, credentials, prompts, source bodies,
payment proofs or raw transaction strings. The graph is for Parley
definitions. Neither the language nor any service writes these rows.

Choose one scope and time window. Record the included services or
projects, source versions, authority, gaps and how identities were
reconciled in the private review notes. Assign small, file-local numbers
to the reviewed identities. Keep them stable within this file, including
across overlapping exports. If linkage or agent attribution is unavailable,
leave out unsupported claims and record the gap. Use partial coverage
if some observations are supported and missing coverage if none are.
Do not guess from text, timestamps, repeated route labels or similar
requests.

```text
parley-measure-v1 MODE START END
traffic COVERAGE
payments COVERAGE
adoption COVERAGE
TIME ORIGIN traffic ATTEMPT REQUEST KIND
TIME ORIGIN payments PAYMENT KIND
TIME ORIGIN adoption RECORD PROJECT KIND
end N
```

The first four lines are required in order. The next three lines show
alternative row shapes. Use zero to 64 rows in any order, then exactly
one footer. `N` counts all rows, including excluded ones and copies.
Use decimal IDs from 1 to 9999. Write all numbers without leading zeros.
Use UTC minutes `YYYY-MM-DDThh:mmZ` with a valid calendar date and
year 0001 to 9999. Include START and exclude END. START must precede END.

- `review` accepts `evidence` from the approved review. `fixture` accepts
  `sample` for a simulation. Mixing these modes is an error. Both accept
  `test` and `example` rows for explicit exclusion.
- Set coverage independently. `missing` means there is no usable source.
  It admits only excluded test or example rows. Both `seen` and `total`
  are unknown. With `partial`, `seen` counts supported observations but
  `total` stays unknown. Use `complete` only when all eligible events in
  the stated scope are covered. Then `seen` equals `total`, even if zero.
- Use printable ASCII with single spaces and LF after every line. The
  complete input must fit in 3072 bytes. Never truncate an extract or
  split it and add the reports. Keys and retries can cross a split.

### What counts

| Source | Kinds | Decision |
|---|---|---|
| `traffic` | `agent`, `human`, `unknown` | Count only attributed inbound agent calls to a Parley tool. Count each distinct attempt at arrival, including refusals. Count its logical request once in the window. |
| `payments` | `settled`, `pending`, `failed`, `reversed`, `quote`, `receipt` | Count each independently confirmed settlement for Parley use once, at settlement time. Only `settled` qualifies. |
| `adoption` | `used`, `installed`, `interest` | Count a distinct external project once when it has confirmed use of a Parley workflow for real work. Use the time of use. Only `used` qualifies. |

A retry has a fresh ATTEMPT and the same REQUEST. The first eligible
attempt in the window establishes the request even if it started earlier.
An unattributed call gives no evidence of agent traffic. A verified
inbound request can count even if it fails. Its outcome never proves
payment or adoption.

For payment evidence, reconcile retries and state changes before input.
Use one final state per PAYMENT as of the cutoff. A second notification
of the same settlement uses the same key. Exclude donations, promises,
sponsorship, charges for unrelated work and reversed payments. No amount,
revenue or payment rate is inferred. An adoption RECORD identifies one
observation. Repeated use of an existing PROJECT adds no new project.
A download, install, star, trial or demo alone cannot establish adoption.
These counts describe activity in the reviewed scope. They cannot identify
unique people, first-ever adopters, retention or a population share.

### Trace and limits

Each decision names the input line. After validating the row, the
counter drops tests and examples before comparing IDs. The other rows
are keyed by source and ATTEMPT, PAYMENT or RECORD. An exact copy
references the first line and adds nothing. Any changed timestamp,
subject or kind for the same key invalidates the file, including across
a window boundary. Out-of-window rows cannot establish a subject.

For an eligible row, `request+attempt`, `settlement` and `project` mark
new credit. `attempt N` credits just an attempt. `repeat-use N` adds
nothing. N points to the first qualifying line for that request or
project. This is file order, independent of chronology. Other decisions
give the exclusion reason. Reordering consistent rows can change line
references but preserves totals.

Exit 0 means the report is complete. Exit 1 rejects invalid data without
a report. Check the reason and line on stderr. Size and encoding errors
apply to the whole file. Exit 2 means usage or stream failure. Discard
any output after a failed write. The footer detects a missing tail.
The counter cannot authenticate evidence, verify coverage, prove that
two local IDs are distinct in the world or recover unobserved activity.

The user still chooses prices, payee, facilitator, channels and any
AgentFund milestone. Keep funding account-wide. The [rule drafts](RULES.md)
remain with the user. Listing requires separate approval. These measurements
authorize no publication, deployment, campaign, payment or live test.
