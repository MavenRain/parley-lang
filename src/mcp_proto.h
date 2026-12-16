/* Pure MCP stdio JSON-RPC 2.0 protocol layer.
   Depends only on C99 standard headers and front/json.h. */
#ifndef LANG_MCP_PROTO_H
#define LANG_MCP_PROTO_H

#include <stddef.h>
#include <stdio.h>

#define MCP_LINE_MAX 4194304u
#define MCP_RESPONSE_MAX 8388608u
#define MCP_TOOL_COUNT 9

/* Fixed order of the 9 tools exposed by tools/list and tools/call. */
enum {
  MCP_TOOL_CHECK = 0,
  MCP_TOOL_ADD,
  MCP_TOOL_CALLERS,
  MCP_TOOL_TYPE,
  MCP_TOOL_DEPENDENTS,
  MCP_TOOL_FIND,
  MCP_TOOL_RENAME,
  MCP_TOOL_WHY,
  MCP_TOOL_BUILD
};

/* Growable tool output buffer capped at MCP_RESPONSE_MAX bytes.
   On overflow, data is freed and over is set to 1; later puts are ignored.
   On allocation failure, data is freed and oom is set to 1. */
typedef struct McpText {
  char *data;
  size_t len;
  size_t cap;
  int over;
  int oom;
} McpText;

/* Appends LEN bytes to T. Returns 0 on success, -1 on overflow or OOM. */
int mcp_text_put(McpText *t, const char *bytes, size_t len);

/* Tool handler callback. TOOL is one of MCP_TOOL_* (0..MCP_TOOL_COUNT-1).
   Both UTF-8 arguments are NUL terminated. An absent second argument
   is NULL. Returns 0 on success and nonzero on a tool fault. */
typedef int (*McpToolFn)(void *ctx, int tool, const char *arg, size_t arg_len,
                         const char *second, size_t second_len, McpText *out);

typedef struct McpConfig {
  McpToolFn tool;
  void *tool_ctx;
  const char *version;
} McpConfig;

struct McpChunk;

typedef struct McpServer {
  McpConfig cfg;
  struct McpChunk *chunks;
  size_t arena_live;
  size_t arena_peak;
  char *resp;
  size_t resp_len;
  size_t resp_cap;
  const char *static_resp;
  size_t static_len;
  int use_static;
} McpServer;

void mcp_server_init(McpServer *s, const McpConfig *cfg);
void mcp_server_free(McpServer *s);

/* Runs one isolated protocol step on LINE[0, LEN) (UTF-8, without trailing LF).
   Returns 1 when a response is ready (see mcp_resp_data / mcp_resp_len),
   or 0 for a notification (no output). */
int mcp_handle(McpServer *s, const char *line, size_t len);

/* Runs the LF-delimited stdio server loop on IN and OUT.
   Returns 0 on EOF, or 2 on a read, write or flush error. */
int mcp_serve(McpServer *s, FILE *in, FILE *out);

/* Response and memory accessors. */
const char *mcp_resp_data(const McpServer *s);
size_t mcp_resp_len(const McpServer *s);
size_t mcp_arena_live(const McpServer *s);
size_t mcp_arena_peak(const McpServer *s);
size_t mcp_resp_cap(const McpServer *s);

#endif
