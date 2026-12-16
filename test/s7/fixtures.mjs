/* In-memory peers. None of the fixture constructors imports a provider,
   opens a connection, reads environment variables or starts a process. */
import assert from 'node:assert/strict';

export const question = '--sandbox /tmp\n/command \0水';
export const answer = '水🚲';
export const hidden = 'private fixture payload';
export const models = ['fixture-a', 'fixture-c', 'fixture-p'];
export const pins = [
  ['@agentclientprotocol/sdk', '2.15.0'],
  ['@openai/codex-sdk', '0.177.4'],
  ['@earendil-works/pi-coding-agent', '1.10.0']
];

export function descriptor(provider, extra = {}) {
  return {provider, mode:0, model:models[provider], turn:1500, reply:16, bytes:8,
          count:6, grace:30, ...extra};
}

export const delta = text => ({sessionUpdate:'agent_message_chunk', content:{type:'text', text}});
export const message = (text, type = 'item.completed') =>
  ({type, item:{type:'agent_message', id:'id', text}});
export const update = delta => ({type:'message_update',
  assistantMessageEvent:{type:'text_delta', delta}, message:{role:'assistant'}});
export const assistant = (content, stopReason = 'stop', usage) =>
  ({role:'assistant', stopReason, content:[{type:'text', text:content}], usage});
export const end = message => [{type:'message_end', message}, {type:'turn_end', message},
                               {type:'agent_end', messages:[message]}];
export const completed = usage => ({type:'turn.completed', usage});
export const bytes = text => new TextEncoder().encode(text);
export const sleep = ms => new Promise(resolve => setTimeout(resolve, ms));

export function trace(provider) {
  switch (provider) {
  case 0: return [
    {sessionUpdate:'agent_thought_chunk', content:{type:'text', text:hidden}},
    {sessionUpdate:'user_message_chunk', content:{type:'text', text:hidden}},
    delta('水'), {sessionUpdate:'tool_call', kind:'read', status:'pending',
                 toolCallId:'1', title:hidden, rawInput:hidden},
    {sessionUpdate:'tool_call_update', toolCallId:'1', status:'failed', rawOutput:hidden},
    {sessionUpdate:'usage_update', used:12, size:30}, delta('🚲')
  ];
  case 1: return [
    {type:'item.completed', item:{type:'reasoning', text:hidden}},
    message('preview', 'item.updated'),
    {type:'item.started', item:{type:'command_execution', id:'2', command:hidden}},
    {type:'item.completed', item:{type:'command_execution', id:'2', status:'failed',
                                 aggregated_output:hidden, exit_code:1}},
    message('prior'), message(answer),
    completed({input_tokens:11, output_tokens:3, cached_input_tokens:0, reasoning_output_tokens:1})
  ];
  case 2: return [
    {type:'message_update', assistantMessageEvent:{type:'thinking_delta', delta:hidden}},
    update('draft'), {type:'tool_execution_start', toolName:'write', args:hidden},
    {type:'tool_execution_end', toolName:'write', isError:true, result:hidden},
    ...end(assistant(answer, 'stop', {input:0, output:3, cacheWrite:0}))
  ];
  }
}

export function fixture(provider, options = {}) {
  const stats = {opened:0, sent:0, closed:0, cancel:0, off:0, forced:0, entered:[], order:[]};
  const events = options.events ?? trace(provider);
  const root = '/private/fixture';
  const model = {provider:'openai', id:models[2], api:'openai-responses'};
  const [name, version] = pins[provider];
  const site = {name, version, root, home:'/private/empty', sandbox:options.mode ?? 0,
    path:'/private/launcher.mjs', retries:0, extraPrompts:0, stats};
  function start(value) {
    stats.sent++;
    stats.entered.push(value);
    assert.equal(value, question);
    if (options.thrown) throw options.thrown;
  }
  function close() {
    stats.order.push('transport.close');
    stats.closeOrder = [!!stats.disconnect,stats.off];
    stats.closed++;
    return options.close?.();
  }
  function cancel() { stats.cancel++; }
  function late(fn) { options.late?.(fn); }

  if (provider === 0) {
    site.acpPolicy = {root, mode:site.sandbox, model:models[0], retries:0,
                      extraPrompts:0, extensions:false};
    site.connect = () => ({stream:{}, close, force() { stats.forced++; }});
    class ClientApp {
      onNotification(method, fn) {
        assert.equal(method,'session/update');
        this.update = fn;
      }
      onRequest(method, fn) {
        assert.equal(method,'session/request_permission');
        this.permit = fn;
      }
      connect() {
        const send = update => this.update({params:{sessionId:options.sessionId ?? 'id', update}});
        const agent = {
          notify:async method => { assert.equal(method,'session/cancel'); cancel(); },
          request:async (method, data) => {
            switch (method) {
            case 'initialize':
              assert.equal(data.protocolVersion,1);
              assert.deepEqual(data.clientCapabilities,{});
              return {protocolVersion:1, agentCapabilities:{sessionCapabilities:{close:{}}}};
            case 'session/new':
              stats.opened++;
              assert.deepEqual(data,{cwd:root, mcpServers:[]});
              await options.opening?.();
              return {sessionId:'id', configOptions:'configOptions' in options ? options.configOptions :
                [{id:'model', category:'model', type:'select', currentValue:options.model ?? models[0]}]};
            case 'session/prompt':
              assert.equal(data.sessionId,'id');
              assert.equal(data.prompt.length,1);
              assert.equal(data.prompt[0].type,'text');
              start(data.prompt[0].text);
              late(send);
              for (const event of events) await send(event);
              if (options.permission) stats.permission = await thisClient.permit({params:{sessionId:'id'}});
              await options.block?.();
              return {stopReason:options.stop ?? 'end_turn'};
            case 'session/close':
              stats.order.push('session/close');
              stats.sessionClosed = (stats.sessionClosed ?? 0) + 1;
              await options.closing?.();
              stats.order.push('session/closed');
              return {};
            default: throw new Error('unexpected method');
            }
          }
        };
        const thisClient = this;
        return {agent, close() { stats.order.push('client.close'); stats.disconnect = true; }};
      }
    }
    site.sdk = {PROTOCOL_VERSION:1, ClientApp, ndJsonStream() {}};
  } else if (provider === 1) {
    class Codex {
      constructor(config) { stats.config = config; }
      startThread(config) {
        stats.opened++;
        stats.thread = config;
        return {
          id:options.thread ?? null,
          async runStreamed(input, {signal}) {
            start(input);
            signal.addEventListener('abort',cancel,{once:true});
            await options.opening?.();
            async function* items() {
              try {
                yield {type:'thread.started', thread_id:'id'};
                yield {type:'turn.started'};
                yield* events;
                await options.block?.();
              } finally { await close(); }
            }
            const it = items();
            return {events:{[Symbol.asyncIterator]() {
              return {
                next:() => it.next(),
                return:() => { stats.returned = (stats.returned ?? 0) + 1; return it.return(); }
              };
            }}};
          }
        };
      }
    }
    site.sdk = {Codex};
  } else {
    const settingsManager = {getProviderRetrySettings:() => ({maxRetries:options.retries ?? 0}),
      getCacheWarmingMode:() => 'off'};
    const runtime = {
      dispose() { stats.order.push('runtime.dispose'); stats.runtimeClosed = true; },
      getAvailableSnapshot:() => options.noModel ? [] : [model],
      getModel:() => model, hasConfiguredAuth:() => true,
      streamSimple() { stats.streams = (stats.streams ?? 0) + 1; }
    };
    site.sdk = {
      SettingsManager:{inMemory(x) { stats.settings = x; return settingsManager; }},
      ModelRuntime:{create:async x => { stats.runtime = x; await options.opening?.(); return runtime; }},
      SessionManager:{inMemory:x => ({cwd:x})},
      DefaultResourceLoader:class {
        constructor(x) { stats.loader = x; }
        async reload() {}
        getExtensions() { return {extensions:options.extensions ?? [], errors:[]}; }
        getAgentsFiles() { return {agentsFiles:[]}; }
      },
      async createAgentSession(config) {
        stats.session = config;
        if (options.implicit) config.modelRuntime.streamSimple(model,{},{maxRetries:0});
        stats.opened++;
        let notify;
        const session = {
          model, messages:[], autoRetryEnabled:!!options.retry, autoCompactionEnabled:false,
          getActiveToolNames:() => options.tools ?? [],
          subscribe(fn) { notify = fn; return () => { stats.order.push('off'); stats.off++; }; },
          async prompt(text, opts) {
            start(text);
            stats.options = opts;
            for (const req of options.requests ?? [])
              config.modelRuntime.streamSimple(req.model ?? model,req.context ?? {},
                {maxRetries:0,...req.options});
            late(notify);
            for (const event of events) {
              if (event.type === 'message_end') session.messages.push(event.message);
              notify(event);
            }
            await options.block?.();
          },
          abort:cancel, dispose:close
        };
        return {session};
      }
    };
  }
  return site;
}
