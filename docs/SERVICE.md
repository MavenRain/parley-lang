# Offline service

`build/langc [--db PATH] serve [--fixture]` reads HTTP/1.1 messages
on stdin and writes replies to stdout. It opens no listener. The example
origin `http://parley.invalid` is a placeholder for the wire format.
Use a local pipe or file. Do not connect to the origin or send money,
wallet data or credentials.

The default process quotes a price for each valid operation. Only
`--fixture` can run one, and each request must include its own matching
test proof. No file or environment variable selects prices or enables
payments. This command never starts a provider, executes a Task or
writes definitions. [MCP](MCP.md) is a separate stdio command.

## Try it

Run the commands separately from the checkout. Use fresh paths in
`build`. The C test client writes the exact CRLF and byte counts.

```console
make check-service
build/servetool check offer > build/offer.http
build/langc serve < build/offer.http
build/servetool check invalid > build/invalid.http
build/langc serve --fixture < build/invalid.http
build/servetool check proof > build/check.http
build/langc serve < build/check.http
build/langc serve --fixture < build/check.http
```

Expect 402 with `PAYMENT_REQUIRED`, 402 with `INVALID_FIXTURE`, 402 with
`FIXTURE_DISABLED` and finally 200. Each 402 quotes two test cents. The
last call checks `def amount := 42` and returns this body.

```json
{"schema":"parley-check-v1","ok":true,"counts":{"parsed":1,"typed":1,"laws_discharged":0},"entries":[],"diagnostics":[]}
```

To reproduce the [OpenAPI examples](../openapi.json) for the other
operations, start with a new graph. Only the explicit CLI add writes
a definition.

```console
printf 'def seed := 1\n' > build/seed.lang
build/langc --db build/example.db add build/seed.lang
build/servetool find proof > build/find.http
build/langc --db build/example.db serve --fixture < build/find.http
build/langc --db build/example.db find Nat
build/servetool bounds proof > build/bounds.http
build/langc serve --fixture < build/bounds.http
```

Find returns one match named `seed`. Compare its key with the next
command, which reads the same private graph directly.
Bounds returns `{"prompts":0,"wall_ms":20002}` for `def ready := done 1`.

## Contract

Use POST and exactly the listed string fields. All prices below are
fictional examples in `TEST_CENT`. They do not set user prices.

| Target | Keys | Existing operation | Test display |
| --- | --- | --- | --- |
| `/v1/check` | `source` | `langc check --json` for a whole program, including its laws | USD 0.02 |
| `/v1/find` | `signature` | `langc --db PATH find` rows in a `matches` array | USD 0.01 |
| `/v1/bounds` | `source`, `name` | `langc bounds` for a named Task or Entry, in `prompts` and `wall_ms` | USD 0.03 |

Check includes the compiler's [R1 checks](PLAN.md#2-r1-for-an-async-agent-workflow).
It makes no claim about live provider availability or permissions.
Check and bounds use fresh compiler state and the embedded domain. They
cannot see the graph or earlier programs. Find needs an explicit private
database chosen at launch. It reads a new snapshot for each call. A
request cannot select a file, database, provider, program to run or
output path. Use only a trusted local graph. All normal admission and
[storage](STORAGE.md) limits still apply.

Send a request line such as `POST /v1/check HTTP/1.1`, then one each
of `Host: parley.invalid`, `Content-Type: application/json` and decimal
`Content-Length`. Count the encoded body in bytes. Use ASCII headers,
CRLF line endings and one empty line. No compression, chunking,
`Upgrade`, `Expect`, query parameters or media type parameters.
`Connection` may be `close` or `keep-alive`. Omit it to keep reading.
Use strict UTF-8 JSON. Empty source is allowed. Names and signatures
must be nonempty. Duplicate fields, extra keys, zero bytes, malformed
escapes and nested input are refused.

| Limit | Handling |
| --- | --- |
| 8,192 bytes including request line and final CRLF pair | 431 and close if no complete header fits |
| 1,048,576 bytes of JSON including escapes and field names | 413. Drain exactly the declared body through 2,097,152 bytes. Above that, close without draining |
| 65,536 bytes of response JSON including its final LF | 500 `RESULT_LIMIT` replaces the entire result |

One complete request produces one flushed response before the next
request is needed. Replies include a byte count, `application/json`
and `Cache-Control: no-store`. Stop on `Connection: close`. Malformed
or ambiguous framing and truncated input get 400 and close. After a
complete frame, bad JSON or fields get 400, an unknown path 404, a
wrong method 405 and a wrong media type 415. The process can then read
another request. A client must finish the advertised body or close
stdin. The transport is synchronous and has no idle timeout.

After admission, a check refusal returns 422 and the full
`parley-check-v1` failure report. Bounds and graph refusals give 422
with one `error` code, including `DB_REQUIRED` for an omitted graph.
Internal errors can give 500 `IO`. No failure includes a success
receipt. Clean EOF and handled refusals exit 0. Usage errors and
transport failures exit 2.

## Fixture handshake

This exercises the header names and JSON envelopes of the
[x402 v2 HTTP transport](https://github.com/x402-foundation/x402/blob/main/specs/transports-v2/http.md).
It uses a private test scheme. The fixture never verifies a real
signature or contacts a facilitator. There is no settlement, time
check, authorization for real use, replay protection or accounting.

1. Omit `PAYMENT-SIGNATURE` to get 402. `PAYMENT-REQUIRED` is standard
   base64 of the compact response body without its final LF. Read the
   resource and the single offer in `accepts`. The integer string
   `amount` counts test cents. `maxTimeoutSeconds` is fixture data.
2. In fixture mode send `PAYMENT-SIGNATURE` with standard base64 of
   compact JSON. Use keys in this order. Set `x402Version` to 2, copy
   `resource`, copy `accepts[0]` as `accepted` and set `payload` to
   `{"proof":"offline"}`. Preserve key order inside both copies. Add
   no whitespace or LF. `build/servetool OP proof` emits this request.
   Each operation has one accepted byte string. A different route,
   amount or encoding results in a new 402 quote. The public sample
   can be reused for another body on the same route.
3. Only 200 includes `PAYMENT-RESPONSE`. Its decoded check value is
   `{"success":true,"transaction":"fixture:check","network":"parley:offline"}`.
   The other transaction labels are `fixture:find` and `fixture:bounds`.

## Discovery and user choices

[server.json](../server.json) is an unpublished
[registry draft](https://static.modelcontextprotocol.io/schemas/2025-12-11/server.schema.json)
for the existing local MCP binary. Its publisher metadata describes
startup from a checkout. No package or remote is offered. Listing needs
separate approval. [OpenAPI 3.1](https://spec.openapis.org/oas/v3.1.0.html)
describes the HTTP messages. Clients need a stdio adapter.
[llms.txt](../llms.txt) links both drafts and the local guides.

[funding.json](../funding.json) and the
[agent donation draft](../.well-known/ai-donate.json) are project
metadata. The user chooses channels, payee, facilitator, actual prices
and any AgentFund milestone. Keep the proposed account-wide funding
file in the handoff. No project override, campaign, live payment,
publication or deployment is part of S11. The [S12 review](MEASUREMENT.md)
keeps test calls and receipts out of actual counts.
