/* Local HTTP fixtures on stdio. The caller alone selects the graph. */
#ifndef PARLEY_SERVE_H
#define PARLEY_SERVE_H

#include <stdio.h>

#define SERVE_RESULT_MAX 65536u
typedef struct {
  char body[SERVE_RESULT_MAX + 2];
  char payment[1024];
} ServeReply;

int serve_run(const char *db_path, int fixture, FILE *in, FILE *out);
int serve_request(const char *db_path, int fixture, const char *path, const char *proof,
                  const char *body, size_t len, ServeReply *reply);
int serve_error(ServeReply *reply, int status, const char *code);
/* NAME selects bounds. Otherwise write a check report, including on refusal. */
const char *serve_source(const char *source, const char *name, FILE *out);

#endif
