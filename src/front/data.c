#include "front/data.h"
#include "front/task.h"

#include <string.h>

/* These names are fixed in the embedded domain. A program cell cannot
   supply an implementation of a primitive's result type. */
static const FamilyInfo *domain(Machine *m, const char *name, uint32_t params) {
  for (uint32_t i = 0; i < m->family_count; ++i) {
    const FamilyInfo *f = &m->families[i];
    if (f->origin != ORIGIN_DOMAIN) break;
    if (!strcmp(f->name, name) && f->param_count == params && !f->index_count)
      return f;
  }
  diag_fail(m->diag, "DOMAIN_FAMILY", m->def, "missing checked domain cell %s", name);
  return NULL;
}

const Value *data_type(Machine *m, const char *name) {
  const FamilyInfo *f = domain(m, name, 0);
  if (!f) return NULL;
  return val_make(m, OP_FAMILY, (uint32_t)(f - m->families), 0, NULL, NULL, NULL);
}

const Value *result_type(Machine *m, const Value *target) {
  const FamilyInfo *f = domain(m, "Result", 2);
  const Value *err = f ? data_type(m, "DecodeFault") : NULL;
  if (!f || !err) return NULL;
  return val_make(m, OP_FAMILY, (uint32_t)(f - m->families), 2, target, err, NULL);
}

const Value *turn_result_type(Machine *m) {
  const FamilyInfo *f = domain(m, "Result", 2);
  const Value *a = f ? data_type(m, "Reply") : NULL;
  const Value *e = a ? data_type(m, "Fault") : NULL;
  if (!e) return NULL;
  return val_make(m, OP_FAMILY, (uint32_t)(f - m->families), 2, a, e, NULL);
}

const Value *dialog_result_type(Machine *m, const Value *summary) {
  const Value *turn = turn_result_type(m);
  if (!turn) return NULL;
  const Value *list = val_make(m, OP_LIST, 0, 1, turn->args[0], NULL, NULL);
  const Value *base = val_make(m, OP_FAMILY, turn->inst, 2, list, turn->args[1], NULL);
  if (!summary) return base;
  const Value *items = val_make(m, OP_LIST, 0, 1, summary, NULL, NULL);
  return val_make(m, OP_PROD, 0, 2, base, items, NULL);
}

const Value *dialog_result(Machine *m, const Value *replies, const Value *fault) {
  const Value *type = dialog_result_type(m, NULL);
  if (!type) return NULL;
  const Value *args[] = {type->args[0], type->args[1], fault ? fault : replies};
  return data_point(m, "Result", fault != NULL, args, 3);
}

const Value *data_point(Machine *m, const char *family, uint32_t tag, const Value *const *args, uint32_t n) {
  const FamilyInfo *f = domain(m, family, !strcmp(family, "Result") ? 2u : 0u);
  if (!f) return NULL;
  if (tag >= f->ctor_count || n != f->param_count + m->ctors[f->first_ctor + tag].field_count) {
    diag_fail(m->diag, "DOMAIN_FAMILY", m->def, "unexpected constructor of %s", family);
    return NULL;
  }
  for (uint32_t i = 0; i < n; ++i)
    if (!args[i]) return NULL;
  return val_ctor(m, f->first_ctor + tag, args, n);
}

static int empty(const Value *v) {
  return v->kind == VAL_TEXT && !v->text.len;
}

static int fits(Machine *m, const Value *a, const Value *b) {
  if (!a || !b) return 0;
  if (empty(a) || empty(b)) return 1;
  if (a->kind != VAL_TEXT || b->kind != VAL_TEXT ||
      a->text.len > TEXT_BYTES_MAX || b->text.len > TEXT_BYTES_MAX - a->text.len)
    return diag_fail(m->diag, "TEXT_BOUND", m->def, "cannot prove append fits in 65536 bytes");
  return 1;
}

static int model_name(const Value *v) {
  if (!v || v->kind != VAL_TEXT || !v->text.len || v->text.len > 128u) return 0;
  for (size_t i = 0; i < v->text.len; i++) {
    unsigned char c = (unsigned char)v->text.data[i];
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) continue;
    if (!i || (c != '.' && c != '-' && c != '_')) return 0;
  }
  return 1;
}

static int limits(Machine *m, const Core *t, const Env *env) {
  static const char *const names[] = {"turnTime", "replyBytes", "eventBytes", "eventCount", "cleanupTime"};
  static const uint64_t caps[] = {2147483647u, TEXT_BYTES_MAX, TEXT_BYTES_MAX, 4096u, 2147483647u};
  for (uint32_t i = 0; i < 5; ++i) {
    const Value *x = eval_core(m, env, t->args[i]);
    if (i != 3) x = val_is(x, OP_CTOR) && x->argc == 1 ? x->args[0] : NULL;
    if (!x || x->kind != VAL_NAT || x->nat > caps[i] || (!i && !x->nat))
      return diag_fail(m->diag, "LIMIT_RANGE", m->def, "%s must reduce to %u through %u",
                       names[i], !i ? 1u : 0u, (unsigned)caps[i]);
  }
  /* 4096 * 65536 event bytes plus one separate 65536-byte terminal
     fit in a 32-bit region. The two allowances never borrow capacity. */
  return 1;
}

int data_premise(Machine *m, const Core *t, const Env *env, uint32_t level) {
  if (!t) return 0;
  if (t->kind != CORE_OP) return 1;
  if (t->op == OP_DIALOG_INTRO || t->op == OP_STEP)
    return dialog_value(m, eval_core(m, env, t), level);
  if ((t->op == OP_APPEND || t->op == OP_CTOR) &&
      !op_instance_arity_ok(m, t->op, t->inst, t->argc))
    return diag_fail(m->diag, "TYPE_MISMATCH", m->def, "invalid data operation arity");
  if (t->op == OP_APPEND) {
    const Value *a = eval_core(m, env, t->args[0]);
    return a && fits(m, a, eval_core(m, env, t->args[1]));
  }
  if (t->op != OP_CTOR) return 1;
  const FamilyInfo *f = &m->families[m->ctors[t->inst].family];
  if (f->origin != ORIGIN_DOMAIN) return 1;
  if (!strcmp(f->name, "Limits")) return limits(m, t, env);
  if (!strcmp(f->name, "InputLimits")) {
    const Value *n = eval_core(m, env, t->args[0]);
    const Value *b = n ? eval_core(m, env, t->args[1]) : NULL;
    if (!n || n->kind != VAL_NAT || n->nat > INPUT_COUNT_MAX || !val_is(b, OP_CTOR) ||
        b->argc != 1 || b->args[0]->kind != VAL_NAT || b->args[0]->nat > TEXT_BYTES_MAX)
      return diag_fail(m->diag, "INPUT_LIMIT", m->def, "expected fixed caps of at most %u arguments and %u bytes each",
                       INPUT_COUNT_MAX, TEXT_BYTES_MAX);
  }
  if (!strcmp(f->name, "Agent") && !model_name(eval_core(m, env, t->args[0])))
    return diag_fail(m->diag, "AGENT_MODEL", m->def, "expected a fixed model identifier of 1 to 128 bytes");
  return 1;
}

const Value *data_reduce(Machine *m, Op op, const Value *const *a, uint32_t n) {
  if (op == OP_DECODE) {
    if (a[1]->kind == VAL_TEXT && val_is(a[0], OP_FAMILY))
      return decode_cell(m, a[0], a[1]->text);
  } else if (op == OP_LENGTH) {
    if (a[0]->kind == VAL_TEXT) {
      const Value *count = val_nat(m, a[0]->text.len);
      return data_point(m, "Bytes", 0, &count, 1);
    }
  } else {
    if (op == OP_APPEND) {
      if (empty(a[0])) return a[1];
      if (empty(a[1])) return a[0];
    }
    if (a[0]->kind == VAL_TEXT && a[1]->kind == VAL_TEXT) {
      TextSpan x = a[0]->text, y = a[1]->text;
      if (op == OP_COMPARE)
        return data_point(m, "Ordering", (uint32_t)(1 + text_order(x, y)), NULL, 0);
      if (!fits(m, a[0], a[1])) return NULL;
      size_t len = x.len + y.len;
      char *p = arena_alloc(m->arena, len);
      if (!p) {
        diag_fail(m->diag, "OOM", m->def, "no memory for append");
        return NULL;
      }
      memcpy(p, x.data, x.len);
      memcpy(p + x.len, y.data, y.len);
      return val_text(m, (TextSpan){p, len});
    }
  }
  return val_op(m, VAL_STUCK, op, 0, 0, a, n);
}
