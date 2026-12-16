#include "front/task.h"
#include "front/data.h"

#include <string.h>

static int core_mentions_var(const Core *t, uint32_t target, unsigned depth) {
  if (!t || depth >= EVAL_DEPTH_LIMIT) return 0;
  if (t->kind == CORE_VAR) return t->index == target;
  int binds = t->kind == CORE_LAM || t->kind == CORE_PI || t->kind == CORE_SIGMA ||
              t->kind == CORE_PLAM || t->kind == CORE_PATHP;
  if (core_mentions_var(t->a, target, depth + 1u) ||
      core_mentions_var(t->b, binds ? target + 1u : target, depth + 1u))
    return 1;
  for (uint32_t i = 0; i < t->argc; ++i)
    if (core_mentions_var(t->args[i], target, depth + 1u))
      return 1;
  return 0;
}

static int core_uses_var_as_task(Machine *m, const Core *t, uint32_t target, unsigned depth);
static int core_term_task_param_rec(Machine *m, const Core *k, uint32_t arg_idx, unsigned depth);

static int pi_param_is_univ(Machine *m, const Value *type, uint32_t idx) {
  if (!type) return 0;
  unsigned char *saved_reads = m->reads;
  unsigned char *saved_freads = m->family_reads;
  uint64_t saved_fuel = m->fuel;
  m->reads = NULL;
  m->family_reads = NULL;
  m->fuel = EVAL_FUEL_STEPS;
  const Value *t = type;
  uint32_t i = 0;
  int res = 0;
  while (t && t->kind == VAL_PI && i <= idx && i < EVAL_DEPTH_LIMIT) {
    if (i == idx) {
      res = t->dom && t->dom->kind == VAL_UNIV;
      break;
    }
    const Value *arg = val_is(t->dom, OP_INTERVAL) ? val_ivar(m, i) : val_var(m, i);
    t = closure_apply(m, t, arg);
    ++i;
  }
  m->reads = saved_reads;
  m->family_reads = saved_freads;
  m->fuel = saved_fuel;
  return res;
}

static int def_param_is_task(Machine *m, const DefInfo *d, uint32_t idx, unsigned depth) {
  if (!d || depth >= EVAL_DEPTH_LIMIT) return 0;
  if (idx < 64u) return (int)((d->task_params >> idx) & 1u);
  if (!d->task_params_many) return 0;
  if (!pi_param_is_univ(m, d->type, idx)) return 0;
  const Core *p = d->annotation;
  for (uint32_t i = 0; p && p->kind == CORE_PI; ++i, p = p->b) {
    if (i == idx) {
      if (core_uses_var_as_task(m, p->b, 0u, depth + 1u)) return 1;
      break;
    }
  }
  return core_term_task_param_rec(m, d->body, idx, depth + 1u);
}

static int def_has_task_param_from(Machine *m, const DefInfo *d, uint32_t from, unsigned depth) {
  if (!d || depth >= EVAL_DEPTH_LIMIT) return 0;
  if (d->task_params_many) {
    if (from < 64u && (d->task_params >> from) != 0u) return 1;
    const Core *p = d->annotation;
    for (uint32_t i = 0; p && p->kind == CORE_PI; ++i, p = p->b)
      if (i >= from && pi_param_is_univ(m, d->type, i) &&
          core_uses_var_as_task(m, p->b, 0u, depth + 1u))
        return 1;
    return core_has_unapplied_task_params(m, d->body, d->type, from);
  }
  return from < 64u && (d->task_params >> from) != 0u;
}

static int core_term_task_param_rec(Machine *m, const Core *k, uint32_t arg_idx, unsigned depth) {
  if (!k || depth >= EVAL_DEPTH_LIMIT) return 0;
  uint32_t applied = 0;
  const Core *head = k;
  while (head->kind == CORE_APP) {
    ++applied;
    head = head->a;
  }
  if (applied > UINT32_MAX - arg_idx) return 0;
  uint32_t idx = applied + arg_idx;
  if (head->kind == CORE_GLOBAL && head->index < m->def_count)
    return def_param_is_task(m, &m->defs[head->index], idx, depth + 1u);
  if (head->kind == CORE_LAM) {
    uint32_t i = 0;
    const Core *cur = head;
    while (cur && cur->kind == CORE_LAM) {
      if (i == idx) return core_uses_var_as_task(m, cur->b, 0u, depth + 1u);
      cur = cur->b;
      ++i;
    }
    return core_term_task_param_rec(m, cur, idx - i, depth + 1u);
  }
  return 0;
}

int core_term_task_param(Machine *m, const Core *k, uint32_t arg_idx) {
  return core_term_task_param_rec(m, k, arg_idx, 0u);
}

static int core_has_unapplied_rec(Machine *m, const Core *k, const Value *type,
                                  uint32_t applied, unsigned depth) {
  if (!k || depth >= EVAL_DEPTH_LIMIT) return 0;
  uint32_t local_app = 0;
  const Core *head = k;
  while (head->kind == CORE_APP) {
    if (local_app < UINT32_MAX) ++local_app;
    head = head->a;
  }
  uint32_t total_app = applied <= UINT32_MAX - local_app ? applied + local_app : UINT32_MAX;
  if (head->kind == CORE_GLOBAL && head->index < m->def_count)
    return def_has_task_param_from(m, &m->defs[head->index], total_app, depth + 1u);
  if (head->kind == CORE_LAM) {
    uint32_t i = 0;
    const Core *cur = head;
    while (cur && cur->kind == CORE_LAM) {
      if (i >= total_app && (!type || pi_param_is_univ(m, type, i - local_app)) &&
          core_uses_var_as_task(m, cur->b, 0u, depth + 1u))
        return 1;
      cur = cur->b;
      ++i;
    }
    /* Advance normalized type past any unapplied leading lambdas before recursing. */
    const Value *rest_type = type;
    if (rest_type && i > local_app) {
      unsigned char *saved_reads = m->reads;
      unsigned char *saved_freads = m->family_reads;
      uint64_t saved_fuel = m->fuel;
      m->reads = NULL;
      m->family_reads = NULL;
      m->fuel = EVAL_FUEL_STEPS;
      for (uint32_t s = 0; s < i - local_app && rest_type && rest_type->kind == VAL_PI; ++s) {
        const Value *arg = val_is(rest_type->dom, OP_INTERVAL) ? val_ivar(m, s) : val_var(m, s);
        rest_type = closure_apply(m, rest_type, arg);
      }
      m->reads = saved_reads;
      m->family_reads = saved_freads;
      m->fuel = saved_fuel;
    }
    return core_has_unapplied_rec(m, cur, rest_type,
                                  total_app > i ? total_app - i : 0u, depth + 1u);
  }
  return 0;
}

int core_has_unapplied_task_params(Machine *m, const Core *k, const Value *type, uint32_t applied) {
  return core_has_unapplied_rec(m, k, type, applied, 0u);
}

static int core_uses_var_as_task(Machine *m, const Core *t, uint32_t target, unsigned depth) {
  if (!t || depth >= EVAL_DEPTH_LIMIT) return 0;
  if (t->kind == CORE_OP && (t->op == OP_TASK || t->op == OP_DONE) && t->argc >= 1u &&
      core_mentions_var(t->args[0], target, depth + 1u))
    return 1;
  if (t->kind == CORE_APP) {
    uint32_t count = 0;
    const Core *head = t;
    while (head->kind == CORE_APP) {
      ++count;
      head = head->a;
    }
    const Core *cur = t;
    for (uint32_t i = count; i > 0u; --i, cur = cur->a) {
      if (core_term_task_param_rec(m, head, i - 1u, depth + 1u) &&
          core_mentions_var(cur->b, target, depth + 1u))
        return 1;
      if (core_uses_var_as_task(m, cur->b, target, depth + 1u))
        return 1;
    }
    return core_uses_var_as_task(m, head, target, depth + 1u);
  }
  int binds = t->kind == CORE_LAM || t->kind == CORE_PI || t->kind == CORE_SIGMA ||
              t->kind == CORE_PLAM || t->kind == CORE_PATHP;
  if (core_uses_var_as_task(m, t->a, target, depth + 1u) ||
      core_uses_var_as_task(m, t->b, binds ? target + 1u : target, depth + 1u))
    return 1;
  for (uint32_t i = 0; i < t->argc; ++i)
    if (core_uses_var_as_task(m, t->args[i], target, depth + 1u))
      return 1;
  return 0;
}

static void mark_task_param(Machine *m, DefInfo *d, uint32_t idx) {
  if (!pi_param_is_univ(m, d->type, idx)) return;
  if (idx < 64u) d->task_params |= (uint64_t)1u << idx;
  else d->task_params_many = 1u;
}

static void collect_tail_params(Machine *m, DefInfo *d, const Core *cur,
                                uint32_t offset, uint32_t applied, unsigned depth) {
  if (!cur || depth >= EVAL_DEPTH_LIMIT) return;
  while (cur->kind == CORE_APP) {
    if (applied < UINT32_MAX) ++applied;
    cur = cur->a;
  }
  if (cur->kind == CORE_GLOBAL && cur->index < m->def_count) {
    const DefInfo *g = &m->defs[cur->index];
    for (uint32_t k = applied; k < 64u; ++k)
      if ((g->task_params >> k) & 1u) mark_task_param(m, d, offset + (k - applied));
    if (g->task_params_many) {
      uint32_t start = applied < 64u ? 64u : applied;
      for (uint32_t k = start; k < start + 64u; ++k)
        if (def_param_is_task(m, g, k, depth + 1u))
          mark_task_param(m, d, offset + (k - applied));
      if (def_has_task_param_from(m, g, start + 64u, depth + 1u)) d->task_params_many = 1u;
    }
    return;
  }
  if (cur->kind == CORE_LAM) {
    uint32_t k = 0;
    for (; cur && cur->kind == CORE_LAM; ++k, cur = cur->b) {
      if (k >= applied && core_uses_var_as_task(m, cur->b, 0u, depth + 1u))
        mark_task_param(m, d, offset + (k - applied));
    }
    uint32_t next_off = k > applied ? offset + (k - applied) : offset;
    uint32_t next_app = k < applied ? applied - k : 0u;
    collect_tail_params(m, d, cur, next_off, next_app, depth + 1u);
  }
}

void def_compute_task_params(Machine *m, DefInfo *d) {
  d->task_params = 0u;
  d->task_params_many = 0u;
  const Core *p = d->annotation;
  for (uint32_t i = 0; p && p->kind == CORE_PI; ++i, p = p->b)
    if (core_uses_var_as_task(m, p->b, 0u, 0u)) mark_task_param(m, d, i);
  collect_tail_params(m, d, d->body, 0u, 0u, 0u);
}

/* Inspect the complete signature, including empty containers, unchosen
   cases and phantom type parameters. A checked uniform recursive field
   refers back to this same signature. Never unfold its values here. */
static int data_shape(Machine *m, const Value *t, int open, unsigned depth, unsigned *work) {
  if (!t || !*work || depth > 64u) return 0;
  --*work;
  if (t->kind == VAL_VAR) return open;
  if (t->kind != VAL_OP) return 0;
  if (t->op == OP_UNIT || t->op == OP_TEXT || t->op == OP_NAT ||
      t->op == OP_FLAG || t->op == OP_NONZERO) return 1;
  if (t->op == OP_FIN) return t->args[0]->kind == VAL_NAT;
  if (t->op == OP_OPTION || t->op == OP_LIST)
    return data_shape(m, t->args[0], open, depth + 1u, work);
  if (t->op == OP_PROD || t->op == OP_SUM)
    return data_shape(m, t->args[0], open, depth + 1u, work) &&
           data_shape(m, t->args[1], open, depth + 1u, work);
  if (t->op != OP_FAMILY || t->inst >= m->family_count) return 0;
  const FamilyInfo *f = &m->families[t->inst];
  if (f->is_cocell_pos || f->index_count || f->block_count != 1 || f->universe ||
      f->param_count != t->argc || !f->ctor_count || f->first_ctor >= m->ctor_count ||
      f->ctor_count > m->ctor_count - f->first_ctor || f->ctor_count > *work) return 0;
  *work -= f->ctor_count;
  const Env *params = NULL;
  for (uint32_t i = 0; i < t->argc; ++i) {
    if (!data_shape(m, t->args[i], open, depth + 1u, work)) return 0;
    params = env_push(m, params, t->args[i]);
    if (!params) return 0;
  }
  for (uint32_t i = 0; i < f->ctor_count; ++i) {
    const CtorInfo *ct = &m->ctors[f->first_ctor + i];
    if (!ct->name || ct->family != t->inst || ct->interval_count || ct->field_count > *work) return 0;
    *work -= ct->field_count;
    const Env *env = params;
    for (uint32_t j = 0; j < ct->field_count; ++j) {
      const FieldInfo *field = &ct->fields[j];
      if (!field->type || field->path || field->fun || field->dependent) return 0;
      if (!field->recursive &&
          !data_shape(m, eval_core(m, env, field->type), open, depth + 1u, work)) return 0;
      /* The preceding fields cannot occur, but their slots precede the
         parameters in the de Bruijn environment. */
      env = env_push(m, env, val_var(m, j));
      if (!env) return 0;
    }
  }
  return 1;
}

int task_data(Machine *m, const Value *type, int open) {
  unsigned work = 8192;
  unsigned char saved = m->reading;
  m->reading = USE_CONVERSION;
  int ok = data_shape(m, type, open, 0, &work);
  m->reading = saved;
  return ok || diag_fail(m->diag, "TASK_SCOPE", m->def,
                         "expected first-order data without tasks, streams or functions%s",
                         open ? "" : " at a closed type");
}

static int bound(Machine *m, const char *why) {
  return diag_fail(m->diag, "TASK_BOUND", m->def, "%s", why);
}

int task_entry(const Machine *m, const Value *t) {
  return val_is(t, OP_FAMILY) && t->inst < m->family_count &&
         m->families[t->inst].origin == ORIGIN_DOMAIN &&
         !strcmp(m->families[t->inst].name, "Entry");
}

static int number(const Value *v, uint32_t cap, uint32_t *out) {
  if (val_is(v, OP_CTOR) && v->argc == 1) v = v->args[0];
  if (!v || v->kind != VAL_NAT || v->nat > cap) return 0;
  *out = (uint32_t)v->nat;
  return 1;
}

int turn_limits(Machine *m, const Value *v, TurnLimits *l) {
  return (val_is(v, OP_CTOR) && v->argc == 5 &&
          number(v->args[0], INT32_MAX, &l->turn_ms) && l->turn_ms &&
          number(v->args[1], TEXT_BYTES_MAX, &l->reply_bytes) &&
          number(v->args[2], TEXT_BYTES_MAX, &l->event_bytes) &&
          number(v->args[3], 4096, &l->events) &&
          number(v->args[4], INT32_MAX, &l->cleanup_ms)) ||
         bound(m, "a turn needs five statically known Limits fields");
}

static int merge(Machine *m, TaskBudget *a, const TaskBudget *b, int alternatives) {
  if (alternatives) {
    if (a->prompts < b->prompts) a->prompts = b->prompts;
    if (a->wall_ms < b->wall_ms) a->wall_ms = b->wall_ms;
    if (a->events < b->events) a->events = b->events;
    if (a->event_bytes < b->event_bytes) a->event_bytes = b->event_bytes;
    if (a->reply_bytes < b->reply_bytes) a->reply_bytes = b->reply_bytes;
  } else {
    if (a->prompts > TASK_PROMPTS_MAX - b->prompts || a->wall_ms > UINT32_MAX - b->wall_ms)
      return bound(m, "exceeds 64 prompts or the 32-bit millisecond bound");
    if (a->event_bytes > TASK_STORAGE_MAX - b->event_bytes)
      return bound(m, "event reservations exceed the mock storage quota");
    a->prompts += b->prompts;
    a->wall_ms += b->wall_ms;
    a->events += b->events;
    a->event_bytes += b->event_bytes;
    a->reply_bytes += b->reply_bytes;
  }
  a->writes |= b->writes;
  /* A serial site reserves the full prompt and reply envelope. Preserve
     that bound through both joins and sequencing, as in the manifest. */
  if (a->session_bytes || b->session_bytes)
    a->session_bytes = a->prompts * TEXT_BYTES_MAX + a->reply_bytes;
  return a->reply_bytes + a->session_bytes <= TASK_STORAGE_MAX - a->event_bytes ||
         bound(m, "cannot reserve all event slots, terminals and session history");
}

typedef struct {
  Machine *m;
  uint32_t level, work;
  uint32_t parameters;
  int schematic;
} Analysis;

static const Value *unknown(Analysis *a) {
  return val_var(a->m, a->level++);
}

static int check_value(Analysis *a, const Value *v, uint32_t base_level,
                       uint32_t any_limit, uint32_t walk_level,
                       unsigned depth, int *has_any_var, int *has_outer_var) {
  Machine *m = a->m;
  for (;;) {
    if (!v || m->diag->set || depth > TASK_DEPTH_MAX || !m->fuel) return 0;
    --m->fuel;
    switch (v->kind) {
    case VAL_NAT:
    case VAL_TEXT:
    case VAL_UNIV:
    case VAL_IVAL:
      return 1;
    case VAL_VAR:
      if (has_any_var && v->nat < any_limit) *has_any_var = 1;
      if (has_outer_var && v->nat < base_level) *has_outer_var = 1;
      return 1;
    case VAL_LAM:
      if (v->tag != CLOS_CORE) return 0;
      v = closure_apply(m, v, val_var(m, walk_level));
      ++walk_level;
      ++depth;
      continue;
    case VAL_PLAM:
      if (v->tag != CLOS_CORE) return 0;
      v = closure_apply(m, v, val_ivar(m, walk_level));
      ++walk_level;
      ++depth;
      continue;
    case VAL_PI:
    case VAL_SIGMA:
      if (!check_value(a, v->dom, base_level, any_limit, walk_level, depth + 1u, NULL, NULL))
        return 0;
      v = closure_apply(m, v, val_var(m, walk_level));
      ++walk_level;
      ++depth;
      has_any_var = NULL;
      has_outer_var = NULL;
      continue;
    case VAL_PATHP:
      if (!check_value(a, pathp_end(m, v, 0), base_level, any_limit, walk_level, depth + 1u, NULL, NULL) ||
          !check_value(a, pathp_end(m, v, 1), base_level, any_limit, walk_level, depth + 1u, NULL, NULL))
        return 0;
      v = closure_apply(m, v, val_ivar(m, walk_level));
      ++walk_level;
      ++depth;
      has_any_var = NULL;
      has_outer_var = NULL;
      continue;
    case VAL_APP: {
      int sub = 0;
      if (!check_value(a, v->dom, base_level, walk_level, walk_level, depth + 1u, &sub, has_outer_var) ||
          !check_value(a, v->arg, base_level, any_limit, walk_level, depth + 1u, has_any_var, has_outer_var))
        return 0;
      if (!sub) return 0;
      if (has_any_var && sub) *has_any_var = 1;
      return 1;
    }
    case VAL_PAPP: {
      int sub = 0;
      if (!check_value(a, v->dom, base_level, walk_level, walk_level, depth + 1u, &sub, has_outer_var) ||
          !check_value(a, v->arg, base_level, walk_level, walk_level, depth + 1u, &sub, has_outer_var))
        return 0;
      if (!sub) return 0;
      if (has_any_var && sub) *has_any_var = 1;
      for (uint32_t i = 0; i < v->argc; ++i)
        if (!check_value(a, v->args[i], base_level, any_limit, walk_level, depth + 1u, NULL, NULL))
          return 0;
      return 1;
    }
    case VAL_OP:
    case VAL_STUCK: {
      if (v->op == OP_HCOMP || v->op == OP_TRANSP || v->op == OP_GLUE ||
          v->op == OP_GLUE_ELEM || v->op == OP_UNGLUE || v->op == OP_SYSTEM ||
          v->op == OP_TASK_CELL)
        return 0;
      if (v->kind == VAL_OP) {
        uint32_t start = 0;
        if (v->op == OP_CTOR && v->inst < m->ctor_count) {
          const CtorInfo *ct = &m->ctors[v->inst];
          if (ct->interval_count) return 0;
          if (ct->family < m->family_count) start = m->families[ct->family].param_count;
        }
        if (!v->argc) return 1;
        /* Tail-loop on the last non-scalar argument so both right-recursive
           lists and left-recursive cells stay at constant C stack depth. */
        uint32_t tail = v->argc - 1u;
        for (uint32_t i = v->argc; i > start; --i) {
          const Value *arg = v->args[i - 1u];
          if (arg && arg->kind != VAL_NAT && arg->kind != VAL_TEXT && arg->kind != VAL_VAR &&
              arg->kind != VAL_UNIV && arg->kind != VAL_IVAL &&
              !(arg->kind == VAL_OP && arg->argc == 0u)) {
            tail = i - 1u;
            break;
          }
        }
        for (uint32_t i = 0; i < v->argc; ++i) {
          if (i == tail) continue;
          if (!check_value(a, v->args[i], base_level, any_limit, walk_level, depth + 1u,
                           i < start ? NULL : has_any_var,
                           i < start ? NULL : has_outer_var))
            return 0;
        }
        if (tail < start) {
          has_any_var = NULL;
          has_outer_var = NULL;
        }
        v = v->args[tail];
        continue;
      }
      int sub = 0;
      uint32_t skip_lo = UINT32_MAX, skip_hi = 0;
      if (v->op == OP_ELIM) {
        skip_lo = 0;
        skip_hi = 1;
      } else if (v->op == OP_FOLD_FAMILY && v->inst < m->family_count && v->argc >= 2u) {
        const FamilyInfo *f = &m->families[v->inst];
        if (f->block_count < v->argc) {
          skip_lo = v->argc - 1u - f->block_count;
          skip_hi = v->argc - 1u;
        }
      }
      for (uint32_t i = 0; i < v->argc; ++i) {
        int skip = i >= skip_lo && i < skip_hi;
        if (!check_value(a, v->args[i], base_level, walk_level, walk_level, depth + 1u,
                         skip ? NULL : &sub, skip ? NULL : has_outer_var))
          return 0;
      }
      if (!sub) return 0;
      if (has_any_var) *has_any_var = 1;
      return 1;
    }
    }
  }
}

/* Check finite observations even when there is no Task. Walk the
   transition under fresh variables without unrolling the residual. */
int dialog_value(Machine *m, const Value *v, uint32_t level) {
  Analysis a = {m, level, 0, level, 0};
  return check_value(&a, v, level, level, level, 1, NULL, NULL) ||
         bound(m, "a dialog state, transition or observation cannot produce point data");
}

static int observed(Analysis *a, const Value *fn, unsigned depth) {
  Machine *m = a->m;
  uint32_t lv = a->level;
  const Value *partial = apply_value(m, fn, val_var(m, lv));
  const Value *result = partial ? apply_value(m, partial, val_var(m, lv+1u)) : NULL;
  return check_value(a, result, lv+2u, lv+2u, lv+2u, depth+1u, NULL, NULL);
}

static int watch_cost(Analysis *a, const Value *v, unsigned depth, TaskBudget *out) {
  Machine *m = a->m;
  const Value *agent = v->args[0];
  TurnLimits l;
  if (!turn_limits(m, v->args[2], &l)) return 0;
  if (!val_is(agent, OP_CTOR) || agent->argc != 2 || !val_is(agent->args[1], OP_CTOR))
    return bound(m, "cannot establish the permission of a turn");
  const Value *p = agent->args[1];
  const Value *permission = data_type(m, "Permission");
  if (!permission || p->inst >= m->ctor_count || m->ctors[p->inst].family != permission->inst)
    return bound(m, "invalid turn permission");
  if (!check_value(a, v->args[0], a->level, a->level, a->level, depth + 1u, NULL, NULL) ||
      !check_value(a, v->args[1], a->level, a->level, a->level, depth + 1u, NULL, NULL))
    return 0;
  uint32_t n = 1;
  if (v->op != OP_WATCH) {
    const Value *fuel = v->args[3], *d = v->args[4];
    if (fuel->kind != VAL_NAT || !fuel->nat || fuel->nat > TASK_PROMPTS_MAX)
      return bound(m, "dialog needs a static fuel bound through 64");
    n = (uint32_t)fuel->nat;
    /* The seed may depend on an earlier reply. Validate the transition
       for arbitrary state and reply, including every branch of a stop. */
    if (val_is(d, OP_DIALOG_INTRO)) {
      if (!task_data(m, d->args[0], 0) ||
          !check_value(a, d->args[2], a->level, a->level, a->level, depth+1u, NULL, NULL) ||
          (n > 1 && !observed(a, d->args[1], depth))) return 0;
    } else if (d->kind != VAL_VAR || d->nat >= a->parameters) return 0;
  }
  if (v->op != OP_CONVERSE) {
    uint32_t i = v->op == OP_WATCH ? 3 : 5;
    if (!check_value(a, v->args[i], a->level, a->level, a->level, depth+1u, NULL, NULL) ||
        !observed(a, v->args[i+1], depth) || !observed(a, v->args[i+2], depth)) return 0;
  }
  uint64_t ms = (uint64_t)l.turn_ms + l.cleanup_ms + l.events + 2u;
  if (ms > UINT32_MAX) return bound(m, "turn time exceeds 32-bit milliseconds");
  TaskBudget turn = {0};
  turn.prompts = 1;
  turn.wall_ms = (uint32_t)ms;
  turn.events = l.events;
  turn.event_bytes = l.events * l.event_bytes;
  turn.reply_bytes = l.reply_bytes;
  if (n > 1) turn.session_bytes = TEXT_BYTES_MAX + l.reply_bytes;
  turn.writes = p->inst != m->families[permission->inst].first_ctor;
  for (uint32_t i = 0; i < n; ++i)
    if (!merge(m, out, &turn, 0)) return 0;
  return 1;
}

static const Value *analyze(Analysis *a, const Value *v, unsigned depth, TaskBudget *out);

/* An open match is an alternative, never a free operation. Instantiate
   every arm with fresh neutral fields. A recursive fold must have
   reduced on a statically bounded spine before reaching this point. */
static const Value *alternatives(Analysis *a, const Value *v, unsigned depth, TaskBudget *out) {
  Machine *m = a->m;
  uint32_t from = 0, count = 0;
  const Value *scrut = NULL;
  const FamilyInfo *f = NULL;
  if (v->op == OP_FLAG_IF || v->op == OP_FIN_CASE) {
    from = 1;
    count = v->argc - 1u;
    scrut = v->args[0];
  } else if (v->op == OP_EITHER || v->op == OP_OPTION_ELIM) {
    count = 2;
    scrut = v->args[2];
  } else if (v->op == OP_ELIM || v->op == OP_FOLD_FAMILY) {
    from = v->op == OP_ELIM;
    count = v->argc - 2u;
    scrut = v->args[v->argc - 1u];
    if (v->op == OP_FOLD_FAMILY || v->field) {
      uint32_t id = from ? v->field - 1u : v->inst;
      if (id >= m->family_count) return NULL;
      f = &m->families[id];
      if (f->block_count != 1 || f->ctor_count != count) return NULL;
    }
  }
  if (!count || !scrut) return NULL;
  int has_var = 0;
  if (!check_value(a, scrut, a->level, a->level, a->level, depth + 1u, NULL, &has_var) || !has_var)
    return NULL;
  for (uint32_t i = 0; i < count; ++i) {
    const Value *branch = v->args[from + i];
    uint32_t fields = 0;
    if (f) {
      const CtorInfo *ctor = &m->ctors[f->first_ctor + i];
      if (ctor->interval_count) return NULL;
      fields = ctor->field_count;
      for (uint32_t j = 0; j < fields; ++j)
        if (ctor->fields[j].recursive || ctor->fields[j].path || ctor->fields[j].fun) return NULL;
    } else if (v->op == OP_EITHER || (v->op == OP_OPTION_ELIM && i) ||
               (v->op == OP_ELIM && count == 2)) fields = 1;
    for (uint32_t j = 0; branch && j < fields; ++j)
      branch = apply_value(m, branch, unknown(a));
    TaskBudget arm = {0};
    if (!branch || !analyze(a, branch, depth + 1u, &arm) || !merge(m, out, &arm, 1)) return NULL;
  }
  return unknown(a);
}

/* Return an abstract result along with the costs. Keeping pure results
   and the projections of joins is essential for the unit and swap laws.
   A watch or a race has an unknown result, independent of its schedule. */
static const Value *analyze(Analysis *a, const Value *v, unsigned depth, TaskBudget *out) {
  if (!v || depth > TASK_DEPTH_MAX || a->work >= TASK_NODES_MAX) return NULL;
  ++a->work;
  Machine *m = a->m;
  if (v->kind == VAL_STUCK) return alternatives(a, v, depth, out);
  if (val_is(v, OP_DONE)) {
    if (!task_data(m, v->args[0], a->schematic)) return NULL;
    if (!check_value(a, v->args[1], a->level, a->level, a->level, depth + 1u, NULL, NULL))
      return NULL;
    return v->args[1];
  }
  if (a->schematic && (v->kind == VAL_VAR || v->kind == VAL_APP)) {
    const Value *head = v;
    while (head && head->kind == VAL_APP) head = head->dom;
    if (head && head->kind == VAL_VAR && head->nat < a->parameters)
      return unknown(a);
  }
  if (val_is(v, OP_WATCH) || val_is(v, OP_CONVERSE) || val_is(v, OP_WATCH_DIALOG))
    return watch_cost(a, v, depth, out) ? unknown(a) : NULL;
  if (!val_is(v, OP_THEN) && !val_is(v, OP_BOTH) && !val_is(v, OP_RACE)) return NULL;
  TaskBudget right = {0};
  const Value *x = analyze(a, v->args[0], depth + 1u, out);
  if (!x) return NULL;
  const Value *next = v->op == OP_THEN ? apply_value(m, v->args[1], x) : v->args[1];
  const Value *y = analyze(a, next, depth + 1u, &right);
  if (!y) return NULL;
  if ((out->writes || right.writes) &&
      (v->op == OP_RACE || (v->op == OP_BOTH && out->prompts && right.prompts))) {
    diag_fail(m->diag, "TASK_INTERFERENCE", m->def, "a concurrent WorkspaceWrite has no isolated disposition");
    return NULL;
  }
  if (!merge(m, out, &right, 0)) return NULL;
  if (v->op == OP_THEN) return y;
  if (v->op == OP_BOTH) return val_make(m, OP_PAIR, 0, 2, x, y, NULL);
  return unknown(a);
}

static int entry_cost(Analysis *a, const Value *v, TaskBudget *out) {
  Machine *m = a->m;
  if (!val_is(v, OP_CTOR) || v->argc != 2) return 0;
  const Value *limits = v->args[0];
  if (!val_is(limits, OP_CTOR) || limits->argc != 2 ||
      !number(limits->args[0], INPUT_COUNT_MAX, &out->inputs) ||
      !number(limits->args[1], TEXT_BYTES_MAX, &out->input_bytes))
    return diag_fail(m->diag, "INPUT_LIMIT", m->def, "missing static InputLimits");
  /* All lengths matter. A shorter input may select a more costly arm.
     The contents of each argument are independent symbolic Texts. */
  const Value *args = val_make(m, OP_NIL, 0, 0, NULL, NULL, NULL);
  for (uint32_t n = 0; n <= out->inputs; ++n) {
    TaskBudget branch = {0};
    a->work = 0;
    const Value *t = args ? apply_value(m, v->args[1], args) : NULL;
    if (!analyze(a, t, 1, &branch) || !merge(m, out, &branch, 1)) return 0;
    if (n < out->inputs) args = val_make(m, OP_CONS, 0, 2, unknown(a), args, NULL);
  }
  return 1;
}

int task_budget(Machine *m, uint32_t index, TaskBudget *out) {
  DefInfo *d = &m->defs[index];
  memset(out, 0, sizeof *out);
  if (d->origin != ORIGIN_PROGRAM) return 1;
  m->def = d->name;
  m->fuel = EVAL_FUEL_STEPS;
  const Value *type = d->type;
  uint32_t arity = 0;
  int schematic = 0;
  while (type && type->kind == VAL_PI) {
    const Value *dom = type->dom;
    if (dom->kind == VAL_UNIV || dom->kind == VAL_PI || val_is(dom, OP_TASK))
      schematic = 1;
    const Value *arg = val_is(dom, OP_INTERVAL) ? val_ivar(m, arity) : val_var(m, arity);
    type = closure_apply(m, type, arg);
    ++arity;
  }
  if (!type || m->diag->set) return 0;
  int entry = task_entry(m, type);
  int dialog = val_is(type, OP_DIALOG) ||
    (val_is(type, OP_OPTION) && val_is(type->args[0], OP_PROD) &&
     val_is(type->args[0]->args[1], OP_DIALOG));
  if (!entry && !dialog && !val_is(type, OP_TASK)) return 1;
  /* A parametric library combinator has no independent launch. Still
     check its known work, including branches that ignore the parameter. */
  if (entry && arity) return bound(m, "an Entry must have fixed input limits and no outer arguments");
  if (!entry && !dialog && !task_data(m, type->args[0], schematic)) return 0;
  const Value *v = def_value(m, index);
  for (uint32_t i = 0; v && i < arity; ++i)
    v = apply_value(m, v, val_var(m, i));
  /* Substitution into a checked introduction can reveal a stuck seed. */
  if (dialog) return dialog_value(m, v, arity);
  Analysis a = {m, arity, 0, arity, schematic};
  int ok = entry ? entry_cost(&a, v, out) : analyze(&a, v, 1, out) != NULL;
  if (!ok || m->diag->set)
    return bound(m, "cannot bound the task spine, match or continuation for all inputs");
  uint32_t extra = TASK_FIXED_MS + out->inputs * (out->input_bytes + 1u);
  if (out->wall_ms > UINT32_MAX - extra) return bound(m, "wall bound exceeds 32-bit milliseconds");
  out->wall_ms += extra;
  if (schematic) memset(out, 0, sizeof *out);
  return 1;
}
