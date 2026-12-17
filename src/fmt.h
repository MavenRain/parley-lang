/* Canonical Parley surface syntax. The input is parsed once without a store. */
#ifndef PARLEY_FMT_H
#define PARLEY_FMT_H

#include "front/ast.h"
#include "front/lexer.h"

typedef enum { FMT_OK, FMT_OOM, FMT_TOO_LARGE, FMT_TOO_DEEP } FmtError;

typedef struct {
  Arena *arena;
  char *data;
  size_t len, cap;
  FmtError failed;
} FmtBuf;

/* Output is a byte span in ARENA. Only use it on success. */
int fmt_source(Arena *arena, const char *source, const char *text, size_t len,
               FmtBuf *out, Diag *diag);
/* Compare all source fields except line and column. */
int fmt_decls_equal(const DeclList *a, const DeclList *b);

#endif
