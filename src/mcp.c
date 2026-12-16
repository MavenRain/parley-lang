/* Adapt the errand-lang tool loop at PIN to Parley's in-process CLI.
   Only checked storage operations share data between requests. */
#define _DARWIN_C_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>
#include "db/db.h"
#include "front/front.h"
#include "mcp.h"
#include "mcp_proto.h"

typedef struct {
  const char *db_path;
} McpCtx;

/* Do not reflect compiler diagnostics or the request in a tool fault. */
static int refuse(McpText *out, const char *code) {
  out->len = 0;
  mcp_text_put(out, code, strlen(code));
  return 1;
}

static int mcp_tool(void *ctx, int tool, const char *arg, size_t arg_len,
                    const char *second, size_t second_len, McpText *out) {
  const McpCtx *c = ctx;
  static const char *const operations[MCP_TOOL_COUNT] = {
    NULL, "add", "callers", "type", "dependents", "find", "rename", "why", NULL
  };
  if (tool < 0 || tool >= MCP_TOOL_COUNT || memchr(arg, 0, arg_len) ||
      (second && memchr(second, 0, second_len)))
    return refuse(out, "USAGE");
  if (arg_len > SOURCE_MAX_BYTES || second_len > SOURCE_MAX_BYTES)
    return refuse(out, "IO_SIZE");

  /* Each writer returns a short receipt. Bound the query or launcher even
     before escaping. Reserve a byte for the stream's trailing zero. */
  out->cap = tool == MCP_TOOL_CHECK || tool == MCP_TOOL_ADD || tool == MCP_TOOL_RENAME
               ? 1024u : MCP_RESPONSE_MAX;
  out->data = malloc(out->cap + 1);
  if (!out->data) {
    out->oom = 1;
    return 1;
  }
  FILE *mem = fmemopen(out->data, out->cap + 1, "w");
  if (!mem) return refuse(out, "IO");
  const char *error = operations[tool]
    ? db_tool(c->db_path, operations[tool], arg, second, mem)
    : compiler_tool(tool == MCP_TOOL_BUILD, arg, arg_len, second, mem);
  int failed = fflush(mem) || ferror(mem);
  long n = ftell(mem);
  if (fclose(mem)) failed = 1;
  if (error) return refuse(out, error);
  if (failed || n < 0 || (size_t)n > out->cap) {
    out->over = 1;
    return 1;
  }
  out->len = (size_t)n;
  return 0;
}

int mcp_run(const char *db_path, FILE *in, FILE *out) {
  McpCtx ctx;
  McpConfig cfg;
  McpServer srv;
  int rc;
  ctx.db_path = db_path != NULL ? db_path : "parley.db";
  cfg.tool = mcp_tool;
  cfg.tool_ctx = &ctx;
  cfg.version = MCP_SERVER_VERSION;
  mcp_server_init(&srv, &cfg);
  rc = mcp_serve(&srv, in, out);
  mcp_server_free(&srv);
  return rc;
}
