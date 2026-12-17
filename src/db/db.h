/* The single-threaded storage entry point. Returns -1 for a non-DB command. */
#ifndef PARLEY_DB_H
#define PARLEY_DB_H

#include <stdio.h>

#define DB_KEY_BYTES 48
#define DB_FORMAT 1
#define DB_APP_ID 0x504c5931
/* Pure diagnostic lookup shared by why and check --json. */
typedef struct {
  const char *code, *detail, *hint;
} DbHelp;
const DbHelp *db_help(const char *code);

int db_command(int argc, char **argv);
/* A checked tool call returns a stable diagnostic code or NULL on success. */
const char *db_tool(const char *path, const char *op, const char *arg,
                    const char *second, FILE *out);

#endif
