#!/opt/homebrew/bin/node
/* A stand-in for the Codex CLI, used only by the optional package test.
   No child or socket is opened. Check the SDK's argv and stdin split. */
import process from 'node:process';
import assert from 'node:assert/strict';
import { realpathSync } from 'node:fs';
import { codexArgs } from '../../runtime/runner.mjs';
import { descriptor } from './fixtures.mjs';
const args = process.argv.slice(2);
let input = '';
process.stdin.setEncoding('utf8');
for await (const part of process.stdin) input += part;
const mode = Number(input.endsWith('\nwritable'));
assert.equal(input,'--sandbox /tmp\n/command \0水'+(mode ? '\nwritable' : ''));
// The package test runs from the approved empty root. Compare --cd with
// that directory rather than with the received value itself.
assert.deepEqual(args,codexArgs(descriptor(1,{turn:5000,mode}),realpathSync(process.cwd())));
assert.deepEqual(args.slice(0,2),['exec','--experimental-json']);
assert.equal(args[args.indexOf('--model')+1],'fixture-c');
assert.equal(args[args.indexOf('--sandbox')+1],mode ? 'workspace-write' : 'read-only');
assert.ok(args.includes('model_providers.parley.request_max_retries=0'));
assert.ok(args.includes('model_providers.parley.stream_max_retries=0'));
console.log('{"type":"thread.started","thread_id":"fixture"}');
console.log('{"type":"turn.started"}');
console.log('{"type":"item.completed","item":{"type":"agent_message","text":"水🚲"}}');
console.log('{"type":"turn.completed","usage":{"input_tokens":1},"parleyCacheWriteAbsent":true}');
