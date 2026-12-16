/* One bounded compiler operation per MCP request. */
#ifndef PARLEY_MCP_H
#define PARLEY_MCP_H

#include <stdio.h>

#define MCP_SERVER_VERSION "0.8.0"

const char *compiler_tool(int build, const char *source, size_t len,
                          const char *entry, FILE *out);
int mcp_run(const char *db_path, FILE *in, FILE *out);

#endif
