/* S2 scalar ABI. Input validation is shared by all evaluator calls.
   A successful optional scalar uses the old decimal spelling. Absence
   is the distinct token "none", never a reserved numeric value. */
#include "front/check.h"

#include <string.h>

int entry_of(Machine *m, const Value *type, Entry *e) {
  const Value *t = type;
  memset(e, 0, sizeof *e);
  while (t != NULL && t->kind == VAL_PI && e->param_count < ENTRY_PARAMS_MAX) {
    uint32_t i = e->param_count;
    if (val_is(t->dom, OP_FIN) && t->dom->args[0]->kind == VAL_NAT) {
      e->bound[i] = t->dom->args[0]->nat;
      if (!e->bound[i]) return 0;
    } else if (val_is(t->dom, OP_FLAG)) {
      e->param_flag[i] = 1;
      e->bound[i] = 2;
    } else if (!val_is(t->dom, OP_NAT)) {
      return 0;
    }
    t = closure_apply(m, t, val_var(m, i));
    e->param_count++;
  }
  if (val_is(t, OP_OPTION)) {
    t = t->args[0];
    e->optional = 1;
  }
  e->result_flag = val_is(t, OP_FLAG);
  return e->result_flag || val_is(t, OP_NAT);
}

static int parse_arg(const char *s, uint64_t bound, uint64_t *out) {
  uint64_t n = 0;
  if (!*s || strlen(s) > 20u) return 0;
  while (*s) {
    unsigned digit = (unsigned)(unsigned char)*s++ - (unsigned)'0';
    if (digit > 9u || n > (UINT64_MAX - digit) / 10u) return 0;
    n = n * 10u + digit;
  }
  *out = n;
  return !bound || n < bound;
}

int entry_eval(Machine *m, uint32_t d, const Entry *e, const uint64_t *args,
               uint64_t *value, int *present) {
  const Value *v;
  uint32_t i;
  *present = 1;
  *value = 0;
  for (i = 0; i < e->param_count; ++i)
    if (e->bound[i] && args[i] >= e->bound[i])
      return diag_fail(m->diag, "EVAL_ARGS", m->def, "argument %u outside its domain", i + 1u);
  v = def_value(m, d);
  for (i = 0; i < e->param_count && v; ++i) {
    const Value *a = e->param_flag[i] ?
      val_make(m, args[i] ? OP_FLAG_YES : OP_FLAG_NO, 0, 0, NULL, NULL, NULL) :
      val_nat(m, args[i]);
    v = apply_value(m, v, a);
  }
  if (e->optional && val_is(v, OP_NONE)) {
    *present = 0;
    return 1;
  }
  if (e->optional) v = val_is(v, OP_SOME) ? v->args[0] : NULL;
  if (e->result_flag && (val_is(v, OP_FLAG_YES) || val_is(v, OP_FLAG_NO)))
    *value = val_is(v, OP_FLAG_YES);
  else if (!e->result_flag && v && v->kind == VAL_NAT)
    *value = v->nat;
  else
    return diag_fail(m->diag, "REFUSE_RESIDUAL", m->def, "entry did not compute a scalar");
  return !m->diag->set;
}

/* Keep the normal form limit and reserve space for one bounded Text
   payload, either alone or as a direct field (Prompt, Reply, Event).
   Each control byte can expand to six ASCII bytes in a quoted literal. */
static size_t print_capacity(const Value *v) {
  size_t n = v->kind == VAL_TEXT ? v->text.len : 0;
  if (val_is(v, OP_CTOR)) {
    for (uint32_t i = 0; i < v->argc; ++i) {
      const Value *field = v->args[i];
      if (field && field->kind == VAL_TEXT && field->text.len > n) n = field->text.len;
    }
  }
  return n <= TEXT_BYTES_MAX ? 65536u + 6u * n : 0;
}

int eval_command(Machine *m, const IrProgram *prog, const char *name, char *const *args,
                 int argc, FILE *out) {
  Entry e;
  uint32_t d, i;
  int present;
  uint64_t params[ENTRY_PARAMS_MAX], value;
  m->def = name;
  for (d = 0; d < m->def_count; d++)
    if (!strcmp(name, m->defs[d].name) && m->defs[d].origin == ORIGIN_PROGRAM) break;
  if (d == m->def_count)
    return diag_fail(m->diag, "EVAL_ENTRY", name, "no program definition has this name") + 1;
  if (!entry_of(m, m->defs[d].type, &e)) {
    char *buf;
    const Value *v;
    if (argc)
      return diag_fail(m->diag, "EVAL_ARGS", name, "a non-entry takes no arguments") + 2;
    v = def_value(m, d);
    size_t cap = v ? print_capacity(v) : 0;
    if (!cap) return diag_fail(m->diag, "EVAL_PRINT", name, "invalid normal form") + 1;
    buf = arena_alloc(m->arena, cap);
    if (!buf) return diag_fail(m->diag, "OOM", name, "out of memory") + 1;
    if (!value_print(m, NULL, 0, v, buf, cap))
      return diag_fail(m->diag, "EVAL_PRINT", name, "cannot print a complete normal form") + 1;
    if (fprintf(out, "%s\n", buf) < 0 || fflush(out) != 0 || ferror(out))
      return diag_fail(m->diag, "IO", name, "cannot write output") + 2;
    return 0;
  }
  if (argc < 0 || (uint32_t)argc != e.param_count)
    return diag_fail(m->diag, "EVAL_ARGS", name, "expected %u arguments", e.param_count) + 2;
  for (i = 0; i < e.param_count; ++i)
    if (!parse_arg(args[i], e.bound[i], &params[i]))
      return diag_fail(m->diag, "EVAL_ARGS", name, "invalid unsigned argument %u", i + 1u) + 2;
  size_t k = 0;
  while (k < prog->func_count && strcmp(prog->funcs[k].name, name)) ++k;
  if (k == prog->func_count || !ir_eval(&prog->funcs[k], params, &value, &present))
    return diag_fail(m->diag, "INTERNAL", name, "execution disagrees with the safety proof") + 1;
  if ((present ? fprintf(out, "%llu\n", (unsigned long long)value) < 0 : fputs("none\n", out) < 0) ||
      fflush(out) != 0 || ferror(out))
    return diag_fail(m->diag, "IO", name, "cannot write output") + 2;
  return 0;
}
