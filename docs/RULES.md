# Two draft global rules

For the user to review and install under Q-S1-15. This file has no
effect on agent configuration.

## 1. Choose the language by the work

Use **parley-lang** for a bounded script whose main work is prompting.
Examples include joining parallel reviews in input order, verifying a
finding, retrying an empty reply a fixed number of times and continuing
a private dialog with finite fuel. Make attempts, input limits, roles
and deadlines explicit. Check P and W for every Entry and the whole
job before use. Test offline. A live run requires specific approval,
a cap and a supported permission policy.

Use **errand-lang** for file preparation, text processing, subprocesses,
HTTP and other host work. For a mixed job, prepare bounded inputs in
Errand, run the checked Parley entry and handle its result in Errand.
Include repeated startup and cleanup in the total budget. Split work
only if the required observations survive the split.

Use **neither** when a direct answer or a single existing command will
do, or when editing application code and tests in their own language.
If the requested effect lacks permission or the job cannot be bounded
as required, explain the gap. Keep any prompt test offline.

## 2. Write laws before implementation

For new or changed behavior in parley-lang or errand-lang, write the
laws first. Use the narrowest types that preserve the domain. When
observations share inputs and assumptions, put one outer `Path` over
the compound result, such as `Path (Prod Disposition (List Attempt))`.
Keep independent claims and different quantifiers separate. Write the
mock schedules, expected results and refusal cases before the behavior.

Run the corresponding language's `build/langc check --json FILE`.
Confirm the failure names the missing behavior or the wrong endpoint.
Resolve unrelated errors and repeat. Then implement, rerun the check
and verify the law count, bounds, refusal diagnostics and mock results.
Keep all assertions and their generality. Never weaken a law to get a pass.
