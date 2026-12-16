# Provider turns

The [one-file launcher](WORKFLOW.md) starts offline. `--mock FILE`
uses the same schedule and program results as before. The default has
an empty schedule. Neither path imports an SDK, reads a provider key
or dispatches a real turn. Use a leading `--` to pass option-like text
as arguments.

**Live testing requires separate approval with a prompt cap.** S7 and S8 ran
zero live prompts. The S1 allowance is closed. Keep the installed-SDK
checks separate from `make check`.

## Operator contract

The live argument grammar after the filename is
`--live CAP WORKSPACE INSTALLATION -- [ARG ...]`. This is an explicit
request to use the named installation. CAP is a canonical decimal
integer from 1 to 64, at least the checked prompt bound P and at most
the unspent approved count. An invocation has no knowledge of another
invocation's spend. Account for the whole run, including losing branches.
P counts submitted turns. Internal inference, tokens, prices and remote
rollback have no such bound.

Use only the [pinned host](../PIN) on AArch64 Darwin, a trusted artifact
verified with `langc scan`, and a trusted private installation. Keep
the executable and the installation outside the workspace. The two
directory arguments must be absolute canonical paths, separate and
non-nested. Neither may be the filesystem root. The operator must
control the installation, its dependencies, the executable and the
ancestors of these paths for the run. Use an exclusive workspace.
Concurrent local replacement and an already compromised runtime are
outside the host contract.

- Install the needed package under `INSTALLATION/node_modules` with
  its ordinary production dependencies. No package manager runs in
  the launcher. The resolver checks the package name and exact version,
  entry SHA-256 and selected SDK files in [runner.mjs](../runtime/runner.mjs).
  These checks detect drift in the named files. They do not authenticate
  an entire dependency tree. Verify the installation independently.
- Provide an empty, operator-owned directory `INSTALLATION/empty`
  with mode 0700. Keep engine caches elsewhere. A writable turn also
  requires an empty private workspace at dispatch. A second write to
  a now populated workspace is refused.
- Launch with a clean environment. Remove Node preload, search path
  and coverage options (`NODE_PATH`, `NODE_OPTIONS` and
  `NODE_V8_COVERAGE`). Supply only the provider-specific key needed
  by an approved run (`CODEX_API_KEY` or `OPENAI_API_KEY`). Keep keys
  out of source, arguments, artifacts, schedules, logs and the database.
- Node v23.10.0 needs `--experimental-wasm-jspi`. Deno 2.9.8 uses
  `run --no-config --no-lock --no-remote --cached-only --no-prompt
  --node-modules-dir=manual` with update checks disabled. A provider
  run needs `--allow-read` for the artifact, workspace, trusted install
  and executable paths, `--allow-sys=uid`, `--allow-env` naming
  `NODE_PATH,NODE_OPTIONS,NODE_V8_COVERAGE` plus the active provider key
  (`CODEX_API_KEY` or `OPENAI_API_KEY`), and `--allow-run=/usr/bin/sandbox-exec`.
  Codex also needs `--allow-run` on that exact generated artifact.
  Use the narrow [mock arguments](WORKFLOW.md#build-inspect-and-run)
  for offline work. The separate child owns provider network access: on
  Deno the isolated Pi child scopes `--allow-read` to the executable,
  workspace and trusted installation (retaining `--allow-env` and
  `--allow-sys` under a stripped environment so the Pi SDK can inspect
  unset provider variables and host info), while Codex executes the
  generated artifact under its pinned Node interpreter outside Deno's
  permission model.
- The interpreter in the file header is the pinned Node interpreter.
  The Codex SDK accepts an executable path. It uses the same artifact
  as its bounded command relay even when Deno drives the workflow.
  There is no helper script, companion Wasm file or generated adapter.
  Keep the generated artifact private to the operator and do not grant
  direct execution of it to an untrusted caller that also holds provider
  API keys, because the single-file relay entry points (`PARLEY_CODEX`
  and `PARLEY_PI`) enforce host, path and descriptor checks but assume
  the operator controls who can invoke the executable with a credential.

## Supported modes

| SDK | ReadOnly | WorkspaceWrite |
|---|---|---|
| Antigravity ACP, `@agentclientprotocol/sdk` 2.15.0 | Denied without verified policy | Denied without verified policy |
| Codex, `@openai/codex-sdk` 0.177.4 | Native read-only mode and outer write denial | Native workspace-write mode and an outer allow rule limited to the checked private workspace |
| Pi, `@earendil-works/pi-coding-agent` 1.10.0 | Empty in-memory session, no tools or extensions, outer write denial | Denied |

Preflight checks all reachable descriptors, including later
continuations, before the parent prints P and W and grants the run.
It checks names, SDK availability, capabilities and the requested mode.
Models are data identifiers of 1 to 128 ASCII characters. The first
must be alphanumeric. Later characters may also include dot, hyphen
and underscore. A prompt travels as text through the SDK or stdin.
Neither field is evaluated as a shell command, policy or config key.

The macOS profiles use fixed rules with separate path parameters. They
start with `(allow default)` and deny writes by default, process forks,
execution of other programs, inbound sockets and socket binds. The only
write exception is the approved workspace subtree for a writable turn,
while still denying `file-write-mode` and `file-write-unlink` on the
workspace directory itself so a child cannot widen workspace permissions
or remove the root. No temporary directory exception is added. These
profiles do not restrict host filesystem reads outside `WORKSPACE` (a
sandboxed child or transitive dependency can still read user-readable
files on the host) and live turns do not deny outbound network or local
IPC in Seatbelt. Preflight children also have all networking denied
(`(deny network*)`) and always use the read profile, even for a writable
turn. The launcher checks the directory identities and the executable's
device, inode and digest again before dispatch. No unsupported mode is
downgraded.

### Antigravity

The ACP client uses the fixed native `agy acp` command, sandbox mode,
disabled telemetry and no default customizations. The adapter requires
a verified model, root, mode, disabled extensions and no hidden turns
or retries. [The observed 1.5.14 agent](../probe/CAPABILITY.md)
exposes no sufficient proof. The installed path refuses before it
starts the agent. There is no operator flag to assert that proof.

The offline peer exercises the real SDK's initialize, new session,
prompt, cancel and close interface. The client advertises no tools or
MCP servers, cancels permission requests and requires the current
model to match. It accepts text updates for this session only. Text
chunks form deltas and concatenate into the final text. Context usage
does not establish per-turn counts. Tool notices carry kind and phase.

### Codex

Place the pinned native CLI at `INSTALLATION/bin/codex`. The launcher
checks its digest, size and version in a clean home. It requires
`CODEX_API_KEY`. Each turn uses a fresh thread, no resume or prior
context, approval policy never, disabled search, apps, plugins, shell
and multi-agent features, no extra writable roots and no tool network.
The fixed Responses provider sets request and stream retries to zero
and disables websockets. A bounded, network-denied `features list`
checks the effective CLI settings, including disabled unbounded
connection retries, hooks, daemon auto-start and shell tools.
Version 0.177.4 still reports `unified_exec` and `daemon_updates`
enabled after explicit overrides (`daemon_auto_start` and
`check_for_update_on_startup` remain off, and Codex tool networking is
disabled via `sandbox_workspace_write.network_access=false`). The
launcher requires its OS profile to deny forks, helper execution,
inbound/bind sockets and writes outside the grant, while noting that
live Codex turns run under `(allow default)` in Seatbelt and do not
block outbound network or local IPC at the OS profile layer.
The macOS test verifies denial of both a different executable and a
second instance of the same binary. The relay compares the SDK
argument list against the checked descriptor. It adds ephemeral operation, strict
config, ignored user config and ignored rules. It discards stderr
and checks the stream before the SDK line reader.

Agent messages are snapshots. Only the last completed message supplies
the final reply. A clean process exit is required. The relay preserves
the original presence of the cache-write count before SDK defaulting.

### Pi

A read-only child uses `OPENAI_API_KEY` and a configured built-in
OpenAI Responses model. Settings, sessions and credential storage use
memory. File-based auth, model catalog downloads, context files,
prompt templates, skills, themes, compaction and warming are disabled.
The adapter checks the empty tool set and history, disables provider
and session retries and guards the model call and HTTP request
separately. Only one streaming POST per turn to the fixed Responses endpoint
is allowed. Redirects, tool payloads, a changed model or a repeated
request fail closed.

Text updates supply deltas. The last completed assistant message
supplies final text. Count each finished message once. The HTTP
adapter preserves the provider's original totals and missing fields
before the Pi SDK subtracts cached subsets or inserts zero.

## Serial dialogs

An `ask` or one-turn dialog still opens a fresh session. For a cap above
one, preflight permits only tool-free ReadOnly Pi. Codex uses ephemeral
turns. ACP lacks the policy proof for agy 1.5.14. A statically reachable
unsupported site refuses the whole live run before the first prompt,
even in a later continuation. The adapter cannot emulate a continuing
session with independent asks.

A serial Pi site has one private child and one in-memory session. A
generation begins with a readiness exchange. Each prompt has a new
lease and a fresh observer. The adapter checks that the session is idle,
the configured model and tool policy are unchanged, and the history
matches the completed user and assistant texts. The SDK's initial
system record, if present, must stay fixed. A missing or changed
history gives `Broken LostSession`. An old listener cannot publish
into a new generation. Independent sites have separate owners.

Before each POST the adapter checks the converted request against the
same history and system prompt. It requires `store: false`, excludes
remote conversation and response references, and allows only text
messages. The serialized request, including all previous messages,
must fit in 1 MiB. A request that exceeds this limit fails before
the POST. There is no truncation or fallback to a new session.

The child and parent enforce cumulative pipe limits of 16 MiB and
8192 records per direction. Preflight charges up to six bytes per
escaped text byte and 256 bytes of framing per record. The outgoing
prompt reservation alone limits a serial site to 42 turns. Response
caps can lower that limit. The general language limit is 64 prompts.
An unsupported reservation gives `NoCapacity` before dispatch.

The readiness and prompt messages carry the remaining milliseconds.
The child uses its own clock. The second message can only shorten
the deadline it set at readiness. A fault at readiness ends the
turn without sending the prompt.

On a terminal success, only an immediate continuing step at the same
site can keep the session. A stop, final reply, fault, cancellation
or host failure releases ownership. An open that resolves after
cancellation is closed without dispatch. The launcher drains pending
rejections and limits cleanup to the grace period. It never retries
or replaces the lost session. The host checks elapsed time after
settlement so a late close still counts against the wall bound.

## Limits and failures

Startup refusal exits 2 with a closed diagnostic and no program
output. After dispatch the adapter supplies ABI 1 records. `Refused`,
`TimedOut`, `Over`, `Limited`, `Denied`, `Unavailable` and `Cancelled`
are ordinary faults. `Broken` carries only `Transport`,
`MalformedReply`, `LostSession`, `ProcessExit` or `UnknownReason`.
Unknown error text is never parsed as a command or included in a
fault. Raw SDK exceptions, tool arguments, stderr and reasoning stay
out of the program. The program still owns its public answer text.

The per-turn caps bound delivered notices and reply bytes. A rejected
payload contributes no prefix. Complete earlier notices remain valid.
A byte decoder retains partial scalars and rejects malformed input,
an incomplete final scalar or an unpaired JSON surrogate. A transport
line is limited to 1 MiB. The wire limit is 16 MiB and 8192 lines,
including metadata. Unsupported frames and excess traffic end the
turn. Usage values must be exact nonnegative counts. An absent field
stays absent. Never add cache or reasoning subsets to provider totals.

The launcher checks the session quota and reserves the event and reply
areas before grant. Queued notices share the lease's preview region.
FIFO consumption can compact a snapshot into consumed space.
Only the active generation can publish.
The first observed terminal fixes the result. The launcher stops the
loser, drains late failures and bounds close by the cleanup grace.
A zero grace confirms only cleanup that has already settled when the
terminal is fixed. The isolated Pi child delivers the last terminal
before closing the session. Its exit status then confirms that cleanup.
A later conflicting turn waits for settlement and receives `Denied`
if isolation was not confirmed. The checker still rejects writes in
races and interfering parallel joins.

The [physical host assumptions](WORKFLOW.md#resource-limits-and-o7)
apply. Child startup consumes turn time. Preflight consumes the entry
budget. The launcher reserves time for shutdown and output, enforces
a parent cutoff independent of Wasm and checks remaining time at
child startup. A worker or child receives a relative budget and
anchors it on its own monotonic clock, so a wall clock step between
process starts cannot move a deadline. Codex and Pi children exit if the launcher dies, and the parent
supervisor tracks active child PIDs and stops them on worker expiry.
The relay process group is stopped as one unit on Node (or when Deno
has unrestricted `--allow-run`). Under the documented narrow Deno
`--allow-run` flags, Deno denies process-group signals, so the launcher
sends catchable `SIGTERM` to the Codex relay first (letting its handler
`SIGKILL` the sandboxed `codex` child) before escalating to `SIGKILL` on
the relay alone; a relay stuck in uninterruptible kernel state under
narrow Deno permissions can still strand its child until timeout. Paths under `/System/Volumes/`
are refused because APFS firmlinks give them a second canonical
spelling. These limits assume responsive OS, clocks, I/O and
supervision. They cannot guarantee provider availability, cost or
remote cancellation. See [validation](VALIDATION.md) for the offline
evidence and outstanding live checks.
