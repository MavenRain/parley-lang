/* Replay value-dependent premises, Task budgets and the scalar verifier. Do not call
   the declaration checker on a stored dependent. */
#include "db/internal.h"
#include "front/lower.h"
#include "front/data.h"
#include "flow.h"

static int fits(Store *s, int add, const Value *a, const Value *b) {
  if (!a || !b || a->kind != VAL_NAT || b->kind != VAL_NAT ||
      (add ? a->nat > UINT64_MAX - b->nat : a->nat && b->nat > UINT64_MAX / a->nat))
    return db_error(s, "REFUSE_TRAP", add ? "AddFits evidence failed" : "MulFits evidence failed");
  return 1;
}

/* Only a literal fits discharges a static arithmetic premise. Evidence
   obtained by an option elimination is checked by the IR verifier. */
static int arithmetic(Store *s, const Core *t, const Env *env, uint32_t level) {
  if (!t) return 1;
  Machine *m = &s->m;
  if (t->kind == CORE_OP && t->op == OP_SYSTEM) {
    for (uint32_t k = 0; k + 1u < t->argc; k += 2u) {
      if (!arithmetic(s, t->args[k], env, level)) return 0;
      const Value *key = face_norm(m, eval_core(m, env, t->args[k]));
      if (!key) return 0;
      if (!key->conj_count) {
        if (!arithmetic(s, t->args[k + 1u], env, level)) return 0;
        continue;
      }
      for (uint32_t j = 0; j < key->conj_count; ++j) {
        const Env *fe = NULL;
        if (!env_face(m, env, &key->conj[j], &fe) ||
            !arithmetic(s, t->args[k + 1u], fe, level)) return 0;
      }
    }
    return 1;
  }
  const Env *body = env;
  uint32_t next = level;
  if (t->kind == CORE_LAM || t->kind == CORE_PI || t->kind == CORE_SIGMA ||
      t->kind == CORE_PLAM || t->kind == CORE_PATHP) {
    int interval = t->kind == CORE_PLAM || t->kind == CORE_PATHP;
    body = env_push(m, env, interval ? val_ivar(m, level) : val_var(m, level));
    if (!body) return 0;
    ++next;
  }
  if (!arithmetic(s, t->a, env, level) || !arithmetic(s, t->b, body, next)) return 0;
  for (uint32_t i = 0; i < t->argc; ++i)
    if (!arithmetic(s, t->args[i], env, level)) return 0;
  if (!data_premise(m, t, env, level)) return 0;
  if (t->kind == CORE_OP && (t->op == OP_NAT_ADD || t->op == OP_NAT_MUL) &&
      t->args[2]->kind == CORE_OP && t->args[2]->op == OP_FITS) {
    const Value *x = eval_core(m, env, t->args[0]);
    const Value *y = eval_core(m, env, t->args[1]);
    return fits(s, t->op == OP_NAT_ADD, x, y);
  }
  return 1;
}

static int is_law(Machine *m, const Value *type) {
  uint32_t i = 0;
  while (type && type->kind == VAL_PI && i < EVAL_DEPTH_LIMIT) {
    type = closure_apply(m, type, val_var(m, i));
    ++i;
  }
  return type && type->kind == VAL_PATHP;
}

/* An outer refl is regenerated from its left endpoint. Quoting that
   endpoint can demand a different closure after a dependency changes.
   Keep all other premises in their original order and collect the
   endpoint reads again, including names absent from the new Core. */
static int replay_law(Store *s, Node *n, DefInfo *d) {
  Machine *m = &s->m;
  if (!d->reflexivity || n->kind != 1) return replay_endpoints(m, d);
  uint32_t kept = 0;
  for (uint32_t j = 0; j < m->read_count; ++j) {
    uint32_t i = s->order[j];
    unsigned role = s->uses[i];
    if ((role & USE_ENDPOINT) && !(role & (USE_CONVERSION | USE_ARITHMETIC | USE_ANNOTATION)))
      s->uses[i] = 0;
    else s->order[kept++] = i;
  }
  m->read_count = kept;
  for (uint32_t i = 0; i < n->start.def; ++i) s->uses[i] &= ~USE_ENDPOINT;

  /* The stored type has opaque, possibly cached endpoints. Use the
     same fresh annotation as the original endpoint check. */
  DefInfo fresh = *d;
  fresh.type = eval_core(m, NULL, d->annotation);
  if (!fresh.type || m->diag->set) return 0;
  unsigned char saved = m->reading;
  m->reads = s->uses;
  m->reading = USE_ENDPOINT;
  int ok = replay_endpoints(m, &fresh);
  m->reading = saved;
  m->reads = NULL;
  if (!ok) return 0;
  d->body = fresh.body;
  d->value = NULL;
  return 1;
}

static int replay(Store *s, Node *n, DefInfo *d, int law) {
  Machine *m = &s->m;
  const Value *type = d->type;
  const Core *t = d->body;
  int index = val_is(type, OP_FIN) && t->kind == CORE_NAT;
  int witness = (val_is(type, OP_ADD_FITS) || val_is(type, OP_MUL_FITS)) &&
                t->kind == CORE_OP && t->op == OP_FITS;
  if (index && (type->args[0]->kind != VAL_NAT || t->nat >= type->args[0]->nat))
    return db_error(s, "FIN_RANGE", "index outside the changed Fin bound");
  if (witness && !fits(s, type->op == OP_ADD_FITS, type->args[0], type->args[1])) return 0;
  if ((n->replay & USE_ANNOTATION) && !index && !witness) {
    size_t offset = (size_t)(d - m->defs) - n->start.def;
    const Value *old = eval_core(m, NULL, n->prior_types[offset]);
    if (!old || !conv_values(m, 0, old, type))
      return db_error(s, "DB_CONVERSION", "the declared type changed under normalization");
  }
  if (law && !replay_law(s, n, d))
    return db_error(s, "PATH_END", "could not replay the path endpoints");
  if (n->replay & USE_ENDPOINT) {
    while (t && t->kind == CORE_LAM) t = t->b;
    if (!law || !t || t->kind != CORE_PLAM)
      return db_error(s, "DB_CONVERSION", "unreplayable nested path conversion");
  }
  return !s->diag.set;
}

static int check_conversions(Store *s, Node *n) {
  Blob now, slots;
  if (!conversion_bytes(s, n, n->old_links, &now, &slots)) return 0;
  if (!same_blob(slots, n->guard_slots))
    return db_error(s, "DB_CONVERSION", "a conversion uses a different family binding");
  sqlite3_stmt *st = sql_prepare(s, "SELECT evidence FROM obligation"
                                   " WHERE owner=?1 AND kind='conversion'");
  if (!st) return 0;
  int rc = bind_key(st, 1, &n->old_key);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (rc == SQLITE_DONE) db_error(s, "DB_CORRUPT", "missing conversion evidence");
  if (rc == SQLITE_ROW && db_test(s, "conv_blob", n)) {
    Blob saved = get_blob(s, st, 0);
    if (!s->diag.set && !same_blob(saved, now))
      db_error(s, "DB_CONVERSION", "an unfolded value in the derivation changed");
  }
  return sql_done(s, st, rc, "read conversion evidence");
}

/* Verify conversion and arithmetic premises before decode_node evaluates
   d->annotation, so a broken premise reports DB_CONVERSION or REFUSE_TRAP
   rather than hitting an evaluator INTERNAL assertion. */
int replay_precheck(Store *s, Node *n, int dialog) {
  if (!n->replay) return 1;
  if ((n->replay & USE_CONVERSION) && !check_conversions(s, n)) return 0;
  if (n->kind != 1 && (n->replay & ~USE_REFERENCE))
    return db_error(s, "DB_CONVERSION", "the changed value affects a cell signature");
  /* A transition may start using a different captured value. Recheck
     it even for a transitive change through a plain reference. */
  if ((n->replay & USE_ARITHMETIC) || dialog) {
    Machine *m = &s->m;
    for (uint32_t j = 0; j < n->size.def; ++j) {
      DefInfo *d = &m->defs[n->start.def + j];
      s->subject = m->def = d->name;
      m->fuel = EVAL_FUEL_STEPS;
      if (!arithmetic(s, d->annotation, NULL, 0) || !arithmetic(s, d->body, NULL, 0))
        return 0;
    }
    s->subject = m->def = n->name;
    m->fuel = EVAL_FUEL_STEPS;
  }
  return !s->diag.set;
}

int prove_node(Store *s, Node *n) {
  Machine *m = &s->m;
  unsigned entries = 0;
  IrBudget *budget = db_alloc(s, sizeof *budget * n->size.def);
  if (!budget) return 0;
  if (n->replay & ~USE_REFERENCE) ++s->conversions;
  for (uint32_t j = 0; j < n->size.def; ++j) {
    uint32_t i = n->start.def + j;
    DefInfo *d = &m->defs[i];
    s->subject = m->def = d->name;
    m->fuel = EVAL_FUEL_STEPS;
    int law = is_law(m, d->type);
    if (m->diag->set) return 0;
    n->law |= law;
    n->contract |= val_is(d->type, OP_FIN) || val_is(d->type, OP_ADD_FITS) ||
                   val_is(d->type, OP_MUL_FITS) || val_is(d->type, OP_NONZERO);
    if (n->replay && !replay(s, n, d, law)) return 0;
    if (law) ++s->laws;
    TaskBudget task;
    if (!task_budget(m, i, &task)) return 0;
    if (task.wall_ms) {
      if (task_entry(m, d->type) && !flow_compile(m, i, &task, NULL)) return 0;
      if (n->size.def != 1) return db_error(s, "DB_CORRUPT", "unexpected Task definition group");
      if (!encode_task_budget(s, n, &task)) return 0;
      ++s->budgets;
    }
    IrFunc func;
    int entry = 0;
    if (!lower_definition(m, i, &func, &entry)) return 0;
    if (entry) {
      const char *error = ir_verify(&func, &budget[entries++]);
      if (error) return db_error(s, error, "cannot prove this entry safe for every input");
      ++s->budgets;
    }
  }
  s->subject = m->def = n->name;
  m->fuel = EVAL_FUEL_STEPS;
  return !entries || encode_budget(s, n, budget, entries);
}
