/* The checker and evaluator interface for the scalar target. */
#ifndef LANG_FRONT_CHECK_H
#define LANG_FRONT_CHECK_H

#include "front/core.h"
#include "ir.h"

#define ENTRY_PARAMS_MAX IR_MAX_ARGS

/* The fixed S2 ABI. A zero bound denotes unrestricted Nat. Fin 0 and
   non-literal bounds have no host encoding. */
typedef struct {
  uint32_t param_count;
  int param_flag[ENTRY_PARAMS_MAX];
  uint64_t bound[ENTRY_PARAMS_MAX];
  int result_flag;
  int optional;
} Entry;

/* Checks the domain declarations, then the program, into M. Returns 1, or 0
   after a diagnostic. */
int check_program(Arena *arena, const DeclList *decls, Machine *m, Diag *diag);
/* Returns 1 when TYPE is the type of an entry. */
int entry_of(Machine *m, const Value *type, Entry *out);
int entry_eval(Machine *m, uint32_t d, const Entry *e, const uint64_t *args,
               uint64_t *value, int *present);
/* Evaluates the definition NAME on ARGS and prints the result. Returns 0, 1
   after a diagnostic, or 2 after an EVAL_ARGS or IO diagnostic. */
int eval_command(Machine *m, const IrProgram *prog, const char *name, char *const *args,
                 int arg_count, FILE *out);

#endif
