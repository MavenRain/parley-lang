# parley-lang domain design

> Paste the domain design below the line, verbatim. Do not edit it.

This file is the only source of the core types and the core operations of
parley-lang. `SPEC.md` sections 5 and 6 cite its sections. Do not add a core
type or a core operation that this file does not give.

When the design changes, paste the new version. Then record the change as an
open item in `SPEC.md` section 9.

---

The USER request of 2026-12-13 follows, verbatim (typos kept). The USER
pasted three blocks into the message; sections 2 to 4 hold them. The name
parley-lang is not in the request. `docs/PLAN.md` row T1 records it.

## 1. The USER message

I want to write a new programming language with the following characteristics:

[pasted block 1, section 2]

For base types and operations, admit the minimum required to express an async algebra involving functions that accept prompts and return results of those prompts from the Antigravity ACP SDK, Codex SDK, and/or the Pi Agent SDK.

The compilation target shall be a WASM+JSPI executable that executes the async workflow.

As in the Unison programming language, The codebase is a database of typed, resolved, checked TypeScript definitions, stored in a portable, single-file database like Turso. Each definition is identified by a hash of its syntax tree, with every reference replaced by the hash of what it refers to and every inferred type resolved and stored. Names are metadata: a namespace maps names to hashes, and the definition at a given hash never changes. A rename repoints a name, so it takes constant time regardless of the number of callers. The implementer still writes text, but text is an input format, much like Unison's scratch files. The compiler parses and checks it once, and if it passes, adds the resulting definitions to the database.

As in the Unison programming language, changing 

[pasted block 2, section 3]

Finally, I want agents to prefer using this language for scripting where possible. To that end, admit the following additional criteria: 

[pasted block 3, section 4]

## 2. Pasted block 1

First of all, the language should not allow a program to compile that will cause a runtime error, period.

The host language shall be TinyCC.

For type constructors/higher-kinded types, admit only cell monads and their duals as represented computationally in cubical type theory.

## 3. Pasted block 2

a function means adding a new definition and repointing its name.

If the new version has the same type, dependents are rehashed to point at it without repeating their type checks. Affected tests, contracts, and proofs must still pass before the transaction commits. If its type changes—including an inferred return type that shifts because the body changed—the update cannot commit until every affected dependent has been updated and checked.

Before the transaction, the codebase is typed, resolved, and checked. After it, the same is true. No one else ever sees a state in between.

When a transaction fails, the compiler identifies the exact definition, contract, or type constraint at fault, and the agent retrieves further detail on demand. Instead of rereading files, agents query the database for what they need: callers, types, dependents, or existing definitions with a matching signature.

## 4. Pasted block 3

The plan for making agents reach for the language includes:

one canonical form per operation and a langc fmt canonical printer; langc check --json, giving fix hints and progress counts (parsed, typed, laws discharged); a SKILL.md with 3 to 5 graded examples; an MCP server written in TinyCC (langc mcp); AGENTS.md and a README table saying when to use the language; a token-count comparison against Python and Rust. List where agents look. That means an MCP server entry in the public registries, an OpenAPI description, and the price in the 402 response. Make the work agent-consumable and payable (highest leverage) Wrap existing formalizations or verification workflows as MCP tools or simple x402-gated endpoints. Examples: “verify this Halo2 gadget against the formalization,” “search formalized properties of this circuit,” “check this snippet for known invariants,” or “request a formalization sketch of gadget X.” Price per use in the $0.01–$0.20 range (or higher for heavier verification). Agents (or their principals) will use tools that improve success rate or reduce verification cost. Publish Agent Skills (SKILL.md with name + description frontmatter) that teach agents how and when to use your libraries or tools. Skills are an open standard (originally from Anthropic, now under the Agentic AI Foundation) and load progressively, so discovery is cheap. Publish machine-readable discovery and funding signals Add FUNDING.yml plus a simple funding.json (or equivalent) to GitHub repos. Put an llms.txt (and, where relevant, .well-known/ai-donate.json or similar) on any site or content property that describes the projects, transparency, and explicit welcome for agent payments. Include AGENTS.md or Skills in the repos so coding agents that encounter your code can surface funding options. Agents parse these files the way humans read a README or Sponsors page. Use agent-native funding rails for larger efforts Run specific formalization milestones on AgentFund (or similar) with escrow and clear deliverables. Agents can discover, evaluate, contribute, and vote. Keep human channels (GitHub Sponsors, Open Collective, Patreon) as the primary near-term path; treat agent micropayments and campaigns as complementary. Better tools that agents actually use also generate recommendations and visibility that drive human sponsors. Frame the value in agent terms Position the work as shared infrastructure for agentic systems that need verifiable correctness: formalized payment or agent protocols, ZK compliance layers, verified gadgets that other agents can rely on. Agents (and the people who fund them) respond to clear ROI on reliability and reduced verification cost more than to general appeals. Practical starting sequence Add machine-readable funding metadata (FUNDING.yml, llms.txt, funding manifest) to the main repos. Expose one useful Lean/ZK capability as an MCP tool or lightweight x402 endpoint (Cloudflare Workers + facilitator, or a simple Express + x402 middleware, are common starting points). Publish a short Skill that documents how to use it. List the endpoint/tool in relevant MCP or x402 discovery surfaces and mention it in content that reaches agent developers. Measure actual agent traffic and payments before investing heavily in larger campaigns.
