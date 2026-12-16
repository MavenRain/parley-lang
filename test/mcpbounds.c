/* Exercise the transport without constructing a huge checked program. */
#include "mcp_proto.h"
#include <stdlib.h>
#include <string.h>

static unsigned checks, calls;

static void require(int ok, const char *label) {
  ++checks;
  if (!ok) {
    fprintf(stderr, "mcpbounds: %s\n", label);
    exit(1);
  }
}

static int reply(void *ctx, int tool, const char *arg, size_t n,
                 const char *second, size_t second_len, McpText *out) {
  (void)ctx;
  ++calls;
  require(tool == MCP_TOOL_CHECK && n == 1 && !second && !second_len, "dispatch");
  if (*arg == 'u') return mcp_text_put(out, "\xff", 1);
  if (*arg == 'm') {
    out->oom = 1;
    return 1;
  }
  char block[4096];
  memset(block, *arg == 'q' ? '"' : 'x', sizeof block);
  unsigned k = *arg == 'i' ? 1280 : *arg == 'q' ? 1024 : MCP_RESPONSE_MAX / sizeof block;
  for (unsigned i = 0; i < k; ++i)
    require(!mcp_text_put(out, block, sizeof block), "raw payload within limit");
  if (*arg == 'r') {
    require(mcp_text_put(out, "+", 1) < 0 && out->over && !out->data, "raw overflow");
    require(mcp_text_put(out, "x", 1) < 0 && !out->data, "latched overflow");
  }
  return 0;
}

static void result(McpServer *s, const char *line, const char *expected) {
  require(mcp_handle(s, line, strlen(line)) == 1, "response");
  size_t len = mcp_resp_len(s);
  require(len <= MCP_RESPONSE_MAX && mcp_resp_cap(s) <= MCP_RESPONSE_MAX,
          "encoded result including ID and envelope exceeds 8 MiB");
  require(mcp_arena_live(s) == 0, "no retained parse state");
  char *copy = malloc(len + 1);
  require(copy != NULL, "copy reply");
  memcpy(copy, mcp_resp_data(s), len);
  copy[len] = 0;
  require(strstr(copy, expected) != NULL, expected);
  free(copy);
}

#define HEAD "{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"id\":\""
#define ARGS "\",\"params\":{\"name\":\"check\",\"arguments\":{\"source\":\""
#define END "\"}}}"
#define PING "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"ping\"}"

int main(void) {
  McpServer server;
  McpConfig cfg = {reply, NULL, "test"};
  mcp_server_init(&server, &cfg);
  const char *error = "\"isError\":true";
  result(&server, HEAD "1" ARGS "r" END, error);
  result(&server, HEAD "2" ARGS "u" END, error);
  result(&server, HEAD "3" ARGS "m" END, "-32603");
  result(&server, HEAD "4" ARGS "q" END, error);
  result(&server, HEAD "5" ARGS "x" END, error);
  result(&server, HEAD "6" ARGS "i" END, "\"text\":\"xxxx");
  size_t n = MCP_LINE_MAX - strlen(HEAD ARGS "i" END);
  char *large = malloc(MCP_LINE_MAX + 1u);
  require(large != NULL, "id");
  memcpy(large, HEAD, strlen(HEAD));
  memset(large + strlen(HEAD), 'z', n);
  strcpy(large + strlen(HEAD) + n, ARGS "i" END);
  result(&server, large, error);
  require(mcp_resp_len(&server) > n, "original id on overflow");
  free(large);
  result(&server, PING, "\"id\":5");
  require(calls == 7 && mcp_resp_cap(&server) <= 65536u, "small request after overflow");
  FILE *sink = fopen("/dev/null", "wb");
  FILE *source = fopen("/dev/null", "rb");
  FILE *request = tmpfile();
  require(sink && source && request && fputs(PING, request) >= 0, "stdio fixture");
  rewind(request);
  require(mcp_serve(&server, request, source) == 2, "unwritable output");
  require(mcp_serve(&server, sink, sink) == 2, "unreadable input");
  require(!fclose(source) && !fclose(sink) && !fclose(request), "close fixture");
  mcp_server_free(&server);
  printf("S8 MCP bounds: %u calls, %u assertions\n", calls, checks);
  return 0;
}
