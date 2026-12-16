# Local compiler tools over MCP

Run `make build`, then start `build/langc mcp` over stdio.
Use `build/langc --db PATH mcp` to select one private database for
the server. The default is `parley.db` in its working directory.
A client that can call tools can change that graph. Use a disposable
working directory for experiments.

This is a TinyCC port of the [pinned](../PIN) errand-lang transport.
[The JSON reader](../src/front/json.c) and its header are unchanged
from that revision. [The protocol layer](../src/mcp_proto.c) selects
the nine Parley tools. [The handler](../src/mcp.c) calls the compiler
and graph operations in process. Nothing runs a provider or executes
a generated module.

## Requests

Send one JSON-RPC 2.0 object per line. Each reply is a single flushed
UTF-8 line. For example, these lines negotiate the protocol and check
a small program.

```jsonl
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"example","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"check","arguments":{"source":"def amount := 42"}}}
```

The notification receives no reply. The check returns
`{"jsonrpc":"2.0","id":2,"result":{"content":[{"type":"text","text":"ok\n"}]}}`.

The server accepts protocol revisions `2025-11-25` and `2025-06-18`.
For an unknown version it offers the former. It also handles `ping`
and `tools/list`. IDs are strings or integer tokens. A notification
has no ID and cannot invoke a tool. Batch arrays are unsupported.

## Tools

All arguments are strings. The schemas reject extra argument keys.
There is no request field for selecting a database, input path,
output path, process, SDK or credential.

| Tool | Arguments | Success text |
|---|---|---|
| `check` | `source` | `ok` and a newline after checking the whole program |
| `add` | `source` | [Storage](STORAGE.md#updates) receipt with checked and replayed work |
| `callers` | `target` | Direct callers |
| `type` | `target` | Checked type and key |
| `dependents` | `target` | Transitive dependents |
| `find` | `signature` | Definitions matching the type |
| `rename` | `old`, `new` | Success receipt for the metadata change |
| `why` | `code` | Explanation and repair hint |
| `build` | `source`, optional `entry` | Complete checked `.mjs` text for the selected Entry |

`check` and `build` use independent source programs and the embedded
domain. A definition from an earlier call or from the database is
unavailable in those programs. Omit `entry` only for a source with
one Entry. Build returns the same bytes as the CLI after decoding
the JSON text, including the launcher and embedded Wasm. A client
can save them to a new file and use `langc scan`. The server writes
no launcher file.

`add` and `rename` use the normal checked transactions. A rejected
change leaves the previous graph intact. Readers get a new snapshot
on each request. The server allocates a short receipt buffer before
mutating the graph. A broken pipe after a commit can lose its reply.
Check the current graph before resubmitting. Only checked definitions
and graph data persist. Comments, request metadata and raw diagnostics
stay out of the graph. A source literal is program data. Keep secrets
out of source.

## Limits and failures

- At most 4 MiB before LF, including any CR. A final line at EOF
  also runs. An oversized line is discarded through its delimiter.
- JSON nesting is limited to 512. Reject duplicate decoded keys,
  malformed UTF-8 and unmatched surrogates. The parse arena is limited
  to 256 MiB and released per request. Buffers larger than 64 KiB
  are dropped before reuse.
- Each decoded tool argument fits 1 MiB and cannot contain a zero
  byte. Compiler and [storage limits](STORAGE.md) still apply.
- At most 8 MiB of JSON per reply before LF, including the ID,
  escaping and envelope. An oversized result gives a bounded error
  without a truncated launcher or partial query result.
- JSON errors use `-32700`. Invalid request, missing method handler,
  invalid parameters and internal errors use `-32600` through `-32603`.
  A tool refusal has `isError: true` with a short text result. Pass
  a compiler or storage code to `why` for help. Stdio failure exits 2.
  Clean EOF exits 0.

[The pipe tests](../test/mcptool.c) receive replies before sending
the next request, check isolation and rollback in private directories,
and byte-compare and scan a generated dialog launcher. The
[transport tests](../test/mcpbounds.c) also exercise oversized
results, escaping, a large ID, error recovery and failing streams.
Both run in the offline gate.
