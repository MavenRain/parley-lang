/* The evaluator, conversion, quotation and printing. See front/core.h. */
#include "front/core.h"
#include "front/data.h"
#include "front/task.h"

#include <string.h>

#define PRINT_DEPTH_MAX 200u
#define PRINT_NAMES_MAX PRINT_DEPTH_MAX
#define VARIES 0xffu

static const char *const OP_NAMES[] = {
  [OP_NAT] = "Nat", [OP_FLAG] = "Flag", [OP_UNIT] = "Unit", [OP_PROD] = "Prod",
  [OP_SUM] = "Sum", [OP_OPTION] = "Option", [OP_LIST] = "List",
  [OP_FAMILY] = "?", [OP_UNIT_VAL] = "unit", [OP_FLAG_YES] = "flagYes",
  [OP_FLAG_NO] = "flagNo", [OP_PAIR] = "pair", [OP_INL] = "inl", [OP_INR] = "inr",
  [OP_NONE] = "none", [OP_SOME] = "some", [OP_NIL] = "nil", [OP_CONS] = "cons",
  [OP_PACK] = "pack", [OP_CTOR] = "?", [OP_FIRST] = "first",
  [OP_SECOND] = "second", [OP_EITHER] = "either", [OP_OPTION_ELIM] = "option", [OP_ELIM] = "elim",
  [OP_PURE] = "pure", [OP_MAP] = "map", [OP_BIND] = "bind", [OP_FOLD_NAT] = "fold",
  [OP_FOLD_LIST] = "fold", [OP_FOLD_FAMILY] = "fold", [OP_UNFOLD] = "unfold",
  [OP_FILTER] = "filter", [OP_WITNESS] = "witness", [OP_PAYLOAD] = "payload",
  [OP_NAT_ADD] = "natAdd", [OP_NAT_SUB] = "natSub",
  [OP_NAT_EQ] = "natEq", [OP_NAT_LE] = "natLe",
  [OP_FLAG_IF] = "flagIf",
  [OP_NAT_DIV] = "natDiv", [OP_NAT_MOD] = "natMod", [OP_FIN_VALUE] = "finValue",
  [OP_PROJ] = "?",
  [OP_INTERVAL] = "I", [OP_TRANSP] = "transp",
  [OP_SYSTEM] = "system", [OP_HCOMP] = "hcomp", [OP_FIN] = "Fin",
  [OP_FIN_ADD] = "finAdd", [OP_FIN_NEG] = "finNeg", [OP_FIN_CASE] = "finCase",
  [OP_GLUE] = "Glue", [OP_GLUE_ELEM] = "glue", [OP_UNGLUE] = "unglue",
  [OP_NONZERO] = "NonZero", [OP_NONZERO_OF] = "nonZero", [OP_NONZERO_VALUE] = "nonZeroValue",
  [OP_ADD_FITS] = "AddFits", [OP_MUL_FITS] = "MulFits", [OP_FITS] = "fits",
  [OP_ADD_FITS_OF] = "addFits", [OP_MUL_FITS_OF] = "mulFits", [OP_NAT_MUL] = "natMul",
  [OP_TEXT] = "Text", [OP_APPEND] = "append", [OP_LENGTH] = "length",
  [OP_COMPARE] = "compare", [OP_DECODE] = "decode",
  [OP_TASK] = "Task", [OP_DONE] = "done", [OP_THEN] = "then",
  [OP_BOTH] = "both", [OP_RACE] = "first", [OP_WATCH] = "watch",
  [OP_TASK_CELL] = "taskCell",
  [OP_DIALOG] = "Dialog", [OP_DIALOG_INTRO] = "dialog", [OP_STEP] = "step",
  [OP_CONVERSE] = "converse", [OP_WATCH_DIALOG] = "watchDialog",
};

/* The number of arguments of each operation. VARIES: it comes from the
   family tables. */
static const unsigned char OP_ARITY[] = {
  [OP_NAT] = 0, [OP_FLAG] = 0, [OP_UNIT] = 0, [OP_PROD] = 2, [OP_SUM] = 2,
  [OP_OPTION] = 1, [OP_LIST] = 1, [OP_FAMILY] = VARIES,
  [OP_UNIT_VAL] = 0, [OP_FLAG_YES] = 0, [OP_FLAG_NO] = 0, [OP_PAIR] = 2,
  [OP_INL] = 1, [OP_INR] = 1, [OP_NONE] = 0, [OP_SOME] = 1, [OP_NIL] = 0,
  [OP_CONS] = 2, [OP_PACK] = 2, [OP_CTOR] = VARIES, [OP_FIRST] = 1,
  [OP_SECOND] = 1, [OP_EITHER] = 3, [OP_OPTION_ELIM] = 3, [OP_ELIM] = VARIES, [OP_PURE] = 1,
  [OP_MAP] = 2, [OP_BIND] = 2, [OP_FOLD_NAT] = 3, [OP_FOLD_LIST] = 3,
  [OP_FOLD_FAMILY] = VARIES, [OP_UNFOLD] = 3, [OP_FILTER] = 2, [OP_WITNESS] = 1,
  [OP_PAYLOAD] = 1, [OP_NAT_ADD] = 3, [OP_NAT_SUB] = 2,
  [OP_NAT_EQ] = 2, [OP_NAT_LE] = 2, [OP_FLAG_IF] = 3,
  [OP_NAT_DIV] = 2, [OP_NAT_MOD] = 2, [OP_FIN_VALUE] = 2,
  [OP_PROJ] = 1,
  [OP_INTERVAL] = 0, [OP_TRANSP] = 3,
  [OP_SYSTEM] = VARIES, [OP_HCOMP] = 4, [OP_FIN] = 1, [OP_FIN_ADD] = 3,
  [OP_FIN_NEG] = 2, [OP_FIN_CASE] = VARIES, [OP_GLUE] = 3, [OP_GLUE_ELEM] = 3,
  [OP_UNGLUE] = 4,
  [OP_NONZERO] = 1, [OP_NONZERO_OF] = 1, [OP_NONZERO_VALUE] = 1,
  [OP_ADD_FITS] = 2, [OP_MUL_FITS] = 2, [OP_FITS] = 0, [OP_ADD_FITS_OF] = 2,
  [OP_MUL_FITS_OF] = 2, [OP_NAT_MUL] = 3,
  [OP_TEXT] = 0, [OP_APPEND] = 2, [OP_LENGTH] = 1, [OP_COMPARE] = 2, [OP_DECODE] = 2,
  [OP_TASK] = 1, [OP_DONE] = 2, [OP_THEN] = 2, [OP_BOTH] = 2,
  [OP_RACE] = 2, [OP_WATCH] = 6, [OP_TASK_CELL] = 2,
  [OP_DIALOG] = 0, [OP_DIALOG_INTRO] = 3, [OP_STEP] = 2,
  [OP_CONVERSE] = 5, [OP_WATCH_DIALOG] = 9,
};

int op_arity_ok(Op op, uint32_t argc) {
  return (unsigned)op < sizeof OP_ARITY &&
    (OP_ARITY[op] == VARIES || OP_ARITY[op] == argc);
}

typedef enum {
  SCRUT_VALUE,
  SCRUT_NEUTRAL
} Scrut;

typedef struct {
  const Value **items;
  uint32_t count;
  uint32_t cap;
} ValBuf;

typedef struct {
  const Value *const *cells;
  uint32_t count;
  const Value *tail;
} Spine;


static const Value *oom(Machine *m) {
  diag_fail(m->diag, "OOM", m->def, "the arena limit is reached");
  return NULL;
}

static const Value *internal(Machine *m, const char *what) {
  diag_fail(m->diag, "INTERNAL", m->def, "the evaluator found %s", what);
  return NULL;
}

static int spend(Machine *m, uint64_t steps) {
  if (m->fuel >= steps) {
    m->fuel -= steps;
    return 1;
  }
  m->fuel = 0;
  return diag_fail(m->diag, "EVAL_FUEL", m->def, "the evaluation takes more than %u steps", EVAL_FUEL_STEPS);
}

static int enter(Machine *m) {
  if (m->depth < EVAL_DEPTH_LIMIT) {
    m->depth++;
    return 1;
  }
  return diag_fail(m->diag, "EVAL_DEPTH", m->def, "the evaluation nests deeper than %u levels", EVAL_DEPTH_LIMIT);
}

static Value *new_value(Machine *m, ValKind kind) {
  Value *v = arena_alloc(m->arena, sizeof *v);
  if (v == NULL) {
    oom(m);
    return NULL;
  }
  v->kind = kind;
  v->tag = CLOS_CORE;
  return v;
}

const Value *val_text(Machine *m, TextSpan text) {
  Value *v = new_value(m, VAL_TEXT);
  if (v) v->text = text;
  return v;
}

const Value *val_nat(Machine *m, uint64_t n) {
  Value *v = new_value(m, VAL_NAT);
  if (v != NULL)
    v->nat = n;
  return v;
}

const Value *val_var(Machine *m, uint32_t level) {
  Value *v = new_value(m, VAL_VAR);
  if (v != NULL)
    v->nat = level;
  return v;
}

const Value *val_univ(Machine *m, uint64_t level) {
  Value *v = new_value(m, VAL_UNIV);
  if (v != NULL)
    v->nat = level;
  return v;
}

/* The interval is the free De Morgan algebra. A value is a join
   of conjunctions of literals, in a canonical order (length, then the
   literals), with absorption. ~~i = i, and ~ swaps meet and join. There is
   no rule i /\ ~i = i0: the interval is not Boolean. */

/* 1 when each literal of A is in B. */
static int conj_subset(const IConj *a, const IConj *b) {
  uint32_t i = 0;
  uint32_t j = 0;
  while (i < a->count && j < b->count && a->lits[i] >= b->lits[j]) {
    i += a->lits[i] == b->lits[j];
    j++;
  }
  return i == a->count;
}

static int conj_cmp(const IConj *a, const IConj *b) {
  uint32_t i;
  if (a->count != b->count)
    return a->count < b->count ? -1 : 1;
  for (i = 0; i < a->count; i++)
    if (a->lits[i] != b->lits[i])
      return a->lits[i] < b->lits[i] ? -1 : 1;
  return 0;
}

static int conj_union(Machine *m, const IConj *a, const IConj *b, IConj *out) {
  uint32_t *lits = arena_alloc(m->arena, ((size_t)a->count + b->count + 1u) * sizeof *lits);
  uint32_t i = 0;
  uint32_t j = 0;
  uint32_t k = 0;
  if (lits == NULL) {
    oom(m);
    return 0;
  }
  while (i < a->count || j < b->count) {
    int take_a = j == b->count || (i < a->count && a->lits[i] <= b->lits[j]);
    int take_b = i == a->count || (j < b->count && b->lits[j] <= a->lits[i]);
    lits[k++] = take_a ? a->lits[i] : b->lits[j];
    i += take_a;
    j += take_b;
  }
  out->lits = lits;
  out->count = k;
  return 1;
}

/* The normal form of the join of the N conjunctions CS: absorption, then
   the canonical order. */
static const Value *ival_make(Machine *m, const IConj *cs, uint32_t n) {
  IConj *out = arena_alloc(m->arena, ((size_t)n + 1u) * sizeof *out);
  Value *v;
  uint32_t i;
  uint32_t j;
  uint32_t k = 0;
  int drop;
  if (out == NULL)
    return oom(m);
  for (i = 0; i < n; i++) {
    if (!spend(m, (uint64_t)n))
      return NULL;
    drop = 0;
    for (j = 0; j < n && !drop; j++)
      drop = j != i && conj_subset(&cs[j], &cs[i]) && (cs[j].count < cs[i].count || j < i);
    for (j = k; j > 0 && !drop && conj_cmp(&out[j - 1u], &cs[i]) > 0; j--)
      out[j] = out[j - 1u];
    out[j] = drop ? out[j] : cs[i];
    k += !drop;
  }
  v = new_value(m, VAL_IVAL);
  if (v == NULL)
    return NULL;
  v->conj = out;
  v->conj_count = k;
  return v;
}

static const Value *ival_lit(Machine *m, uint32_t lit) {
  uint32_t *lits = arena_alloc(m->arena, sizeof *lits);
  IConj c;
  if (lits == NULL)
    return oom(m);
  lits[0] = lit;
  c.lits = lits;
  c.count = 1;
  return ival_make(m, &c, 1);
}

const Value *val_ivar(Machine *m, uint32_t level) {
  return ival_lit(m, level * 2u);
}

const Value *val_iend(Machine *m, int side) {
  IConj c;
  c.lits = NULL;
  c.count = 0;
  return ival_make(m, &c, side != 0 ? 1u : 0u);
}

static const Value *ival_join(Machine *m, const Value *a, const Value *b) {
  IConj *cs;
  uint32_t i;
  uint64_t total;
  if (a == NULL || b == NULL)
    return NULL;
  if (a->kind != VAL_IVAL || b->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  total = (uint64_t)a->conj_count + (uint64_t)b->conj_count;
  if (total > UINT32_MAX || (total > 0u && !spend(m, total)))
    return total > UINT32_MAX ? oom(m) : NULL;
  cs = arena_alloc(m->arena, ((size_t)total + 1u) * sizeof *cs);
  if (cs == NULL)
    return oom(m);
  for (i = 0; i < a->conj_count; i++)
    cs[i] = a->conj[i];
  for (i = 0; i < b->conj_count; i++)
    cs[a->conj_count + i] = b->conj[i];
  return ival_make(m, cs, (uint32_t)total);
}

static const Value *ival_meet(Machine *m, const Value *a, const Value *b) {
  IConj *cs;
  uint32_t i;
  uint32_t j;
  uint64_t total;
  if (a == NULL || b == NULL)
    return NULL;
  if (a->kind != VAL_IVAL || b->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  total = (uint64_t)a->conj_count * (uint64_t)b->conj_count;
  if (total > UINT32_MAX)
    return oom(m);
  if (total > 0u && !spend(m, total))
    return NULL;
  cs = arena_alloc(m->arena, ((size_t)total + 1u) * sizeof *cs);
  if (cs == NULL)
    return oom(m);
  for (i = 0; i < a->conj_count; i++)
    for (j = 0; j < b->conj_count; j++)
      if (!conj_union(m, &a->conj[i], &b->conj[j], &cs[i * b->conj_count + j]))
        return NULL;
  return ival_make(m, cs, (uint32_t)total);
}

/* De Morgan: ~(c1 \/ c2) = ~c1 /\ ~c2 and ~(l1 /\ l2) = ~l1 \/ ~l2. */
static const Value *ival_neg(Machine *m, const Value *a) {
  const Value *out;
  const Value *flipped;
  uint32_t i;
  uint32_t j;
  if (a == NULL)
    return NULL;
  if (a->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  out = val_iend(m, 1);
  for (i = 0; i < a->conj_count && out != NULL; i++) {
    if (!spend(m, 1))
      return NULL;
    flipped = val_iend(m, 0);
    for (j = 0; j < a->conj[i].count && flipped != NULL; j++) {
      if (!spend(m, 1))
        return NULL;
      flipped = ival_join(m, flipped, ival_lit(m, a->conj[i].lits[j] ^ 1u));
    }
    out = ival_meet(m, out, flipped);
  }
  return out;
}

static int ival_equal(const Value *a, const Value *b) {
  uint32_t i;
  if (a == NULL || b == NULL || a->kind != VAL_IVAL || b->kind != VAL_IVAL)
    return 0;
  if (a->conj_count != b->conj_count)
    return 0;
  for (i = 0; i < a->conj_count; i++)
    if (conj_cmp(&a->conj[i], &b->conj[i]) != 0)
      return 0;
  return 1;
}

int ival_is_end(const Value *v, int side) {
  if (v == NULL || v->kind != VAL_IVAL)
    return 0;
  return side != 0 ? v->conj_count == 1 && v->conj[0].count == 0 : v->conj_count == 0;
}

/* A literal and its negation are adjacent in a sorted conjunction, and the
   literal is the even one. */
static int conj_empty_face(const IConj *c) {
  uint32_t j;
  for (j = 1; j < c->count; j++)
    if ((c->lits[j - 1u] ^ 1u) == c->lits[j])
      return 1;
  return 0;
}

const Value *face_norm(Machine *m, const Value *phi) {
  IConj *cs;
  uint32_t i;
  uint32_t k = 0;
  if (phi == NULL)
    return NULL;
  if (phi->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  cs = arena_alloc(m->arena, ((size_t)phi->conj_count + 1u) * sizeof *cs);
  if (cs == NULL)
    return oom(m);
  for (i = 0; i < phi->conj_count; i++)
    if (!conj_empty_face(&phi->conj[i]))
      cs[k++] = phi->conj[i];
  return ival_make(m, cs, k);
}

const Value *face_join(Machine *m, const Value *a, const Value *b) {
  return face_norm(m, ival_join(m, a, b));
}

const Value *face_meet(Machine *m, const Value *a, const Value *b) {
  return face_norm(m, ival_meet(m, a, b));
}

static int face_implies(Machine *m, const Value *a, const Value *b) {
  const Value *face = face_norm(m, a);
  const Value *meet = face == NULL ? NULL : face_meet(m, face, b);
  return face != NULL && meet != NULL && ival_equal(face, meet);
}

const Value *ival_face(Machine *m, const Value *r, uint32_t level, int side) {
  /* The literal that the map makes true, and the one it makes false. */
  uint32_t keep = level * 2u + (side != 0 ? 0u : 1u);
  uint32_t kill = keep ^ 1u;
  IConj *cs;
  uint32_t *lits;
  uint32_t i;
  uint32_t j;
  uint32_t n;
  uint32_t k = 0;
  int dead;
  if (r == NULL)
    return NULL;
  if (r->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  {
    int uses = 0;
    for (i = 0; i < r->conj_count && !uses; i++)
      for (j = 0; j < r->conj[i].count && !uses; j++)
        uses = (r->conj[i].lits[j] >> 1u) == level;
    if (!uses)
      return r;
  }
  cs = arena_alloc(m->arena, ((size_t)r->conj_count + 1u) * sizeof *cs);
  if (cs == NULL)
    return oom(m);
  for (i = 0; i < r->conj_count; i++) {
    lits = arena_alloc(m->arena, ((size_t)r->conj[i].count + 1u) * sizeof *lits);
    if (lits == NULL)
      return oom(m);
    dead = 0;
    n = 0;
    for (j = 0; j < r->conj[i].count; j++) {
      dead |= r->conj[i].lits[j] == kill;
      lits[n] = r->conj[i].lits[j];
      n += r->conj[i].lits[j] != keep && r->conj[i].lits[j] != kill;
    }
    cs[k].lits = lits;
    cs[k].count = n;
    k += !dead;
  }
  return ival_make(m, cs, k);
}

static const Value *observe(Machine *m, Observer obs, const Env *env, const Core *p);
static const Value *kan_apply(Machine *m, const Value *k, const Value *r);

static const Value *force(Machine *m, const Env *e) {
  Deferred *d = e->deferred;
  if (!d) return e->value;
  if (!d->forced) {
    unsigned char *outer = m->reads;
    if (d->opaque) {
      m->reads = NULL;
      m->in_def++;
    }
    const Value *v = d->kan_fn != NULL ? kan_apply(m, d->kan_fn, d->kan_arg) :
                     d->observer.term ? observe(m, d->observer, d->scope, d->term) :
                                        eval_core(m, d->scope, d->term);
    if (d->opaque) {
      m->reads = outer;
      m->in_def--;
    }
    if (!d->opaque && m->speculative > 0u)
      return v;
    d->forced = v;
  }
  return d->forced;
}

int env_face(Machine *m, const Env *env, const IConj *c, const Env **out) {
  const Value **vals;
  const Value *v;
  const Env *e;
  uint32_t n = 0;
  uint32_t i;
  uint32_t j;
  for (e = env; e != NULL; e = e->next)
    n++;
  vals = arena_alloc(m->arena, ((size_t)n + 1u) * sizeof *vals);
  if (vals == NULL) {
    oom(m);
    return 0;
  }
  for (e = env, i = 0; e != NULL; e = e->next, i++) {
    v = force(m, e);
    for (j = 0; j < c->count && v != NULL && v->kind == VAL_IVAL; j++)
      v = ival_face(m, v, c->lits[j] >> 1u, (c->lits[j] & 1u) == 0u);
    if (v == NULL)
      return 0;
    vals[i] = v;
  }
  *out = NULL;
  for (i = n; i > 0; i--) {
    *out = env_push(m, *out, vals[i - 1u]);
    if (*out == NULL)
      return 0;
  }
  return 1;
}

const Value *val_op(Machine *m, ValKind kind, Op op, uint32_t inst, uint32_t field, const Value *const *args, uint32_t argc) {
  const Value **copy;
  Value *v;
  uint32_t i;
  for (i = 0; i < argc; i++)
    if (args[i] == NULL)
      return NULL;
  copy = arena_alloc(m->arena, ((size_t)argc + 1u) * sizeof *copy);
  if (copy == NULL)
    return oom(m);
  v = new_value(m, kind);
  if (v == NULL)
    return NULL;
  for (i = 0; i < argc; i++)
    copy[i] = args[i];
  v->op = op;
  v->inst = inst;
  v->field = field;
  v->args = copy;
  v->argc = argc;
  return v;
}

static const Value *make(Machine *m, ValKind kind, Op op, uint32_t inst, uint32_t argc, const Value *a, const Value *b, const Value *c) {
  const Value *args[3];
  args[0] = a;
  args[1] = b;
  args[2] = c;
  return val_op(m, kind, op, inst, 0, args, argc);
}

const Value *val_make(Machine *m, Op op, uint32_t inst, uint32_t argc, const Value *a, const Value *b, const Value *c) {
  return make(m, VAL_OP, op, inst, argc, a, b, c);
}

static const Value *constant(Machine *m, Op op) {
  return make(m, VAL_OP, op, 0, 0, NULL, NULL, NULL);
}

static const Value *flag(Machine *m, int yes) {
  return constant(m, yes ? OP_FLAG_YES : OP_FLAG_NO);
}

const Value *val_arrow(Machine *m, const Value *dom, const Value *cod) {
  Value *v;
  if (dom == NULL || cod == NULL)
    return NULL;
  v = new_value(m, VAL_PI);
  if (v == NULL)
    return NULL;
  v->dom = dom;
  v->arg = cod;
  return v;
}

const Value *val_closure(Machine *m, ValKind kind, const char *name, const Value *dom, const Env *env, const Core *body) {
  Value *v;
  if (body == NULL || (dom == NULL && kind != VAL_LAM && kind != VAL_PLAM))
    return NULL;
  v = new_value(m, kind);
  if (v == NULL)
    return NULL;
  v->name = name;
  v->dom = dom;
  v->env = env;
  v->body = body;
  return v;
}

int val_is(const Value *v, Op op) {
  return v != NULL && v->kind == VAL_OP && v->op == op;
}

const Env *env_push(Machine *m, const Env *env, const Value *value) {
  Env *e;
  if (value == NULL)
    return NULL;
  e = arena_alloc(m->arena, sizeof *e);
  if (e == NULL) {
    oom(m);
    return NULL;
  }
  e->value = value;
  e->next = env;
  return e;
}

static const Value *env_lookup(Machine *m, const Env *env, uint32_t index) {
  uint32_t i;
  for (i = 0; i < index && env != NULL; i++)
    env = env->next;
  if (env == NULL)
    return internal(m, "a variable outside its scope");
  return force(m, env);
}

const Env *env_defer(Machine *m, const Env *into, const Env *scope, const Core *term) {
  Env *e = arena_alloc(m->arena, sizeof *e);
  Deferred *d = arena_alloc(m->arena, sizeof *d);
  if (!e || !d) {
    oom(m);
    return NULL;
  }
  d->term = term;
  d->scope = scope;
  d->opaque = m->in_def > 0u;
  e->next = into;
  e->deferred = d;
  return e;
}

static const Env *env_defer_kan(Machine *m, const Env *into, const Value *fn, const Value *arg) {
  Env *e;
  Deferred *d;
  if (fn == NULL || arg == NULL)
    return NULL;
  e = arena_alloc(m->arena, sizeof *e);
  d = arena_alloc(m->arena, sizeof *d);
  if (!e || !d) {
    oom(m);
    return NULL;
  }
  d->kan_fn = fn;
  d->kan_arg = arg;
  d->opaque = m->in_def > 0u;
  e->next = into;
  e->deferred = d;
  return e;
}

static const Value *apply_kan_lazy(Machine *m, const Value *binder, const Value *fn, const Value *arg) {
  if (binder == NULL || fn == NULL || arg == NULL)
    return NULL;
  if ((binder->kind == VAL_LAM || binder->kind == VAL_PI || binder->kind == VAL_SIGMA) && binder->tag == CLOS_CORE) {
    const Env *ext;
    if (binder->body == NULL)
      return binder->arg;
    ext = env_defer_kan(m, binder->env, fn, arg);
    return ext == NULL ? NULL : eval_core(m, ext, binder->body);
  }
  return closure_apply(m, binder, kan_apply(m, fn, arg));
}

/* A checked argument is only evaluated when the body (or a dependent
   codomain) uses it. This also preserves sharing in the open evaluator. */
const Value *apply_term_lazy(Machine *m, const Value *v, const Env *env, const Core *term) {
  const Env *extended;
  if (!v || !term) return NULL;
  if (v->kind == VAL_LAM || v->kind == VAL_PI || v->kind == VAL_SIGMA) {
    if (v->tag != CLOS_CORE) return closure_apply(m, v, eval_core(m, env, term));
    if (!v->body) return v->arg;
    extended = env_defer(m, v->env, env, term);
    return extended ? eval_core(m, extended, v->body) : NULL;
  }
  return apply_value(m, v, eval_core(m, env, term));
}

const Value *def_value(Machine *m, uint32_t index) {
  DefInfo *d;
  if (index >= m->def_count)
    return internal(m, "an unknown definition");
  d = &m->defs[index];
  machine_read_def(m, index, m->reading);
  if (d->value == NULL) {
      if (d->body == NULL)
        return internal(m, "a definition has no body");
      /* Nested evaluation is behind this target's key. A warm cache
         must record the same dependency as a cold one. */
      unsigned char *outer = m->reads;
      m->reads = NULL;
      m->in_def++;
      d->value = eval_core(m, NULL, d->body);
      m->in_def--;
      m->reads = outer;
  }
  return d->value;
}

static Scrut scrut_of(const Value *v) {
  switch (v->kind) {
  case VAL_VAR:
  case VAL_APP:
  case VAL_STUCK:
  case VAL_PAPP:
    return SCRUT_NEUTRAL;
  case VAL_OP:
    return v->op == OP_GLUE_ELEM ? SCRUT_NEUTRAL : SCRUT_VALUE;
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_UNIV:
  case VAL_LAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_PLAM:
  case VAL_PATHP:
  case VAL_IVAL:
    return SCRUT_VALUE;
  }
  return SCRUT_VALUE;
}

/* 1 when the scrutinee S stops the operation: a neutral S gives the stuck
   operation. */
static int blocked(Machine *m, const Value *s, Op op, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n, const Value **out) {
  switch (scrut_of(s)) {
  case SCRUT_NEUTRAL:
    *out = val_op(m, VAL_STUCK, op, inst, field, a, n);
    return 1;
  case SCRUT_VALUE:
    return 0;
  }
  return 0;
}

static void buf_init(ValBuf *buf) {
  buf->items = NULL;
  buf->count = 0;
  buf->cap = 0;
}

static int buf_push(Machine *m, ValBuf *buf, const Value *v) {
  const Value **grown;
  uint32_t cap;
  uint32_t i;
  if (v == NULL)
    return 0;
  if (buf->count < buf->cap) {
    buf->items[buf->count++] = v;
    return 1;
  }
  cap = buf->cap == 0 ? 16u : buf->cap * 2u;
  grown = arena_alloc(m->arena, (size_t)cap * sizeof *grown);
  if (grown == NULL) {
    oom(m);
    return 0;
  }
  for (i = 0; i < buf->count; i++)
    grown[i] = buf->items[i];
  buf->items = grown;
  buf->cap = cap;
  buf->items[buf->count++] = v;
  return 1;
}

static int spine_of(Machine *m, const Value *xs, Spine *out) {
  ValBuf cells;
  buf_init(&cells);
  while (val_is(xs, OP_CONS)) {
    if (!buf_push(m, &cells, xs) || !spend(m, 1))
      return 0;
    xs = xs->args[1];
  }
  out->cells = cells.items;
  out->count = cells.count;
  out->tail = xs;
  return xs != NULL;
}

static const Value *build_list(Machine *m, const Value *const *items, uint32_t count, const Value *tail) {
  const Value *acc = tail;
  uint32_t i;
  for (i = count; i > 0 && acc != NULL; i--)
    acc = make(m, VAL_OP, OP_CONS, 0, 2, items[i - 1u], acc, NULL);
  return acc;
}

/* The end of a list result: nil stays nil, a neutral end gives OP FIRST
   END. */
static const Value *list_tail(Machine *m, const Value *tail, Op op, uint32_t inst, const Value *first) {
  switch (scrut_of(tail)) {
  case SCRUT_NEUTRAL:
    return make(m, VAL_STUCK, op, inst, 2, first, tail, NULL);
  case SCRUT_VALUE:
    break;
  }
  return val_is(tail, OP_NIL) ? tail : internal(m, "a list that does not end in nil");
}

const Value *apply_value(Machine *m, const Value *fn, const Value *arg) {
  Value *v;
  if (fn == NULL || arg == NULL)
    return NULL;
  if (fn->kind == VAL_LAM)
    return closure_apply(m, fn, arg);
  if (scrut_of(fn) != SCRUT_NEUTRAL)
    return internal(m, "an application of a value that is not a function");
  v = new_value(m, VAL_APP);
  if (v == NULL)
    return NULL;
  v->dom = fn;
  v->arg = arg;
  return v;
}

static const Value *kan_apply(Machine *m, const Value *k, const Value *r);

static const Value *reduce_op(Machine *m, Op op, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n);

const Value *closure_apply(Machine *m, const Value *binder, const Value *arg) {
  const Env *env;
  if (binder == NULL || arg == NULL)
    return NULL;
  if (binder->tag != CLOS_CORE)
    return kan_apply(m, binder, arg);
  if (binder->body == NULL)
    return binder->arg;
  env = env_push(m, binder->env, arg);
  if (env == NULL)
    return NULL;
  return eval_core(m, env, binder->body);
}

const Value *path_apply(Machine *m, const Value *p, const Value *r, const Value *a, const Value *b) {
  Value *v;
  const Value **ends;
  if (p == NULL || r == NULL)
    return NULL;
  if (p->kind == VAL_PLAM)
    return closure_apply(m, p, r);
  if (scrut_of(p) != SCRUT_NEUTRAL)
    return internal(m, "a path application of a value that is not a path");
  /* The end point rule: a neutral path at i0 or i1 is its end. */
  if (ival_is_end(r, 0) && a != NULL)
    return a;
  if (ival_is_end(r, 1) && b != NULL)
    return b;
  ends = arena_alloc(m->arena, 2u * sizeof *ends);
  v = new_value(m, VAL_PAPP);
  if (ends == NULL || v == NULL)
    return oom(m);
  ends[0] = a;
  ends[1] = b;
  v->dom = p;
  v->arg = r;
  v->args = ends;
  v->argc = 2;
  return v;
}

const Value *pathp_end(Machine *m, const Value *v, uint32_t side) {
  if (v == NULL || v->kind != VAL_PATHP || side >= 2u || v->path_ends == NULL)
    return NULL;
  if (v->path_ends->vals[side] == NULL && v->path_ends->cores[side] != NULL) {
    unsigned char *outer = m->reads;
    if (v->path_ends->opaque) {
      m->reads = NULL;
      m->in_def++;
    }
    const Value *end = eval_core(m, v->env, v->path_ends->cores[side]);
    if (v->path_ends->opaque) {
      m->in_def--;
      m->reads = outer;
    }
    if (!v->path_ends->opaque && m->speculative > 0u)
      return end;
    v->path_ends->vals[side] = end;
  }
  return v->path_ends->vals[side];
}

static const Value *reduce_part(Machine *m, Op op, const Value *const *a, uint32_t n, Op ctor, uint32_t index) {
  const Value *out;
  if (blocked(m, a[0], op, 0, 0, a, n, &out))
    return out;
  if (!val_is(a[0], ctor))
    return internal(m, "a projection of a value of the wrong type");
  return a[0]->args[index];
}

static const Value *reduce_either(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[2], OP_EITHER, 0, 0, a, n, &out))
    return out;
  if (val_is(a[2], OP_INL))
    return apply_value(m, a[0], a[2]->args[0]);
  if (val_is(a[2], OP_INR))
    return apply_value(m, a[1], a[2]->args[0]);
  return internal(m, "an either of a value that is not a Sum");
}

/* elim P c1 .. cn x with n = INST + 2. On a neutral or a
   formal hcomp at Sum or Unit, elim stays neutral. FIELD is 0 at Sum
   and Unit, and the family + 1 at a domain family. */
static const Value *elim_family(Machine *m, uint32_t family, const Value *const *a, uint32_t n);

static const Value *reduce_elim(Machine *m, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n) {
  const Value *x = a[n - 1u];
  const Value *out;
  if (field != 0u)
    return elim_family(m, field - 1u, a, n);
  if (blocked(m, x, OP_ELIM, inst, 0, a, n, &out))
    return out;
  if (val_is(x, OP_HCOMP))
    return val_op(m, VAL_STUCK, OP_ELIM, inst, 0, a, n);
  if (inst == 2u && val_is(x, OP_INL))
    return apply_value(m, a[1], x->args[0]);
  if (inst == 2u && val_is(x, OP_INR))
    return apply_value(m, a[2], x->args[0]);
  if (inst == 1u && val_is(x, OP_UNIT_VAL))
    return a[1];
  return internal(m, "an elim of a value that is not a Sum or Unit");
}

static const Value *reduce_option(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[2], OP_OPTION_ELIM, 0, 0, a, n, &out))
    return out;
  if (val_is(a[2], OP_NONE))
    return a[0];
  if (val_is(a[2], OP_SOME))
    return apply_value(m, a[1], a[2]->args[0]);
  return internal(m, "an option of a value that is not an Option");
}

static const Value *reduce_pure(Machine *m, uint32_t inst, const Value *x) {
  switch ((Carrier)inst) {
  case CARRIER_OPTION:
    return make(m, VAL_OP, OP_SOME, 0, 1, x, NULL, NULL);
  case CARRIER_LIST:
    return make(m, VAL_OP, OP_CONS, 0, 2, x, constant(m, OP_NIL), NULL);
  case CARRIER_SUM:
    return make(m, VAL_OP, OP_INR, 0, 1, x, NULL, NULL);
  }
  return internal(m, "an unknown carrier");
}

static const Value *map_list(Machine *m, const Value *f, const Value *xs) {
  Spine s;
  ValBuf out;
  uint32_t i;
  if (!spine_of(m, xs, &s))
    return NULL;
  buf_init(&out);
  for (i = 0; i < s.count; i++)
    if (!buf_push(m, &out, apply_value(m, f, s.cells[i]->args[0])))
      return NULL;
  return build_list(m, out.items, out.count, list_tail(m, s.tail, OP_MAP, CARRIER_LIST, f));
}

static const Value *reduce_map(Machine *m, uint32_t inst, const Value *const *a, uint32_t n) {
  const Value *x = a[1];
  const Value *out;
  if (blocked(m, x, OP_MAP, inst, 0, a, n, &out))
    return out;
  switch ((Carrier)inst) {
  case CARRIER_OPTION:
    return val_is(x, OP_SOME) ? make(m, VAL_OP, OP_SOME, 0, 1, apply_value(m, a[0], x->args[0]), NULL, NULL) : x;
  case CARRIER_SUM:
    return val_is(x, OP_INR) ? make(m, VAL_OP, OP_INR, 0, 1, apply_value(m, a[0], x->args[0]), NULL, NULL) : x;
  case CARRIER_LIST:
    return map_list(m, a[0], x);
  }
  return internal(m, "an unknown carrier");
}

static int buf_append(Machine *m, ValBuf *buf, const Spine *s) {
  uint32_t i;
  for (i = 0; i < s->count; i++)
    if (!buf_push(m, buf, s->cells[i]->args[0]))
      return 0;
  return 1;
}

/* A list bind concatenates the lists F X. A neutral end in any of them
   leaves the whole bind stuck. */
static const Value *bind_list(Machine *m, const Value *const *a, uint32_t n) {
  Spine s;
  Spine t;
  ValBuf out;
  uint32_t i;
  if (!spine_of(m, a[0], &s))
    return NULL;
  if (scrut_of(s.tail) == SCRUT_NEUTRAL)
    return val_op(m, VAL_STUCK, OP_BIND, CARRIER_LIST, 0, a, n);
  buf_init(&out);
  for (i = 0; i < s.count; i++) {
    if (!spine_of(m, apply_value(m, a[1], s.cells[i]->args[0]), &t) || !buf_append(m, &out, &t))
      return NULL;
    if (scrut_of(t.tail) == SCRUT_NEUTRAL)
      return val_op(m, VAL_STUCK, OP_BIND, CARRIER_LIST, 0, a, n);
  }
  return build_list(m, out.items, out.count, list_tail(m, s.tail, OP_BIND, CARRIER_LIST, a[1]));
}

static const Value *reduce_bind(Machine *m, uint32_t inst, const Value *const *a, uint32_t n) {
  const Value *x = a[0];
  const Value *out;
  if (blocked(m, x, OP_BIND, inst, 0, a, n, &out))
    return out;
  switch ((Carrier)inst) {
  case CARRIER_OPTION:
    return val_is(x, OP_SOME) ? apply_value(m, a[1], x->args[0]) : x;
  case CARRIER_SUM:
    return val_is(x, OP_INR) ? apply_value(m, a[1], x->args[0]) : x;
  case CARRIER_LIST:
    return bind_list(m, a, n);
  }
  return internal(m, "an unknown carrier");
}

/* fold step z n: step applied n times to z. */
static const Value *reduce_fold_nat(Machine *m, const Value *const *a, uint32_t n) {
  const Value *acc = a[1];
  const Value *out;
  uint64_t k;
  if (blocked(m, a[2], OP_FOLD_NAT, 0, 0, a, n, &out))
    return out;
  if (a[2]->kind != VAL_NAT)
    return internal(m, "a fold of a value that is not a Nat");
  for (k = 0; k < a[2]->nat && acc != NULL; k++) {
    acc = spend(m, 1) ? apply_value(m, a[0], acc) : NULL;
  }
  return acc;
}

/* fold f z xs: the right fold. The end of the list is folded first. */
static const Value *reduce_fold_list(Machine *m, const Value *const *a) {
  const Value *acc = NULL;
  Spine s;
  uint32_t i;
  if (!spine_of(m, a[2], &s))
    return NULL;
  switch (scrut_of(s.tail)) {
  case SCRUT_NEUTRAL:
    acc = make(m, VAL_STUCK, OP_FOLD_LIST, 0, 3, a[0], a[1], s.tail);
    break;
  case SCRUT_VALUE:
    acc = val_is(s.tail, OP_NIL) ? a[1] : internal(m, "a list that does not end in nil");
    break;
  }
  for (i = s.count; i > 0 && acc != NULL; i--) {
    acc = apply_value(m, apply_value(m, a[0], s.cells[i - 1u]->args[0]), acc);
  }
  return acc;
}

/* The number of constructors of the block of F, or of F. */
static uint32_t block_ctors(const Machine *m, const FamilyInfo *f) {
  if (f->block_count <= 1u)
    return f->ctor_count;
  if (f->block_first >= m->family_count || f->block_count > m->family_count - f->block_first)
    return 0u;
  const FamilyInfo *first = &m->families[f->block_first];
  const FamilyInfo *last = &m->families[f->block_first + f->block_count - 1u];
  if (last->first_ctor < first->first_ctor || last->first_ctor > m->ctor_count ||
      last->ctor_count > m->ctor_count - last->first_ctor)
    return 0u;
  return last->first_ctor + last->ctor_count - first->first_ctor;
}

/* The result type of a fold at FAMILY: CASES[NCASES], or for a block of n
   sorts the target of FAMILY in the n targets before it. */
static const Value *fold_res(const Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases) {
  const FamilyInfo *f = &m->families[family];
  if (f->block_count <= 1u)
    return cases[ncases];
  if (ncases < f->block_count || family < f->block_first || family - f->block_first >= f->block_count)
    return NULL;
  return cases[ncases - f->block_count + (family - f->block_first)];
}

static Core *new_core(Machine *m, CoreKind kind);

/* The sort of the recursive or function field FIELD of a constructor of
   FAMILY: the head of its type (or Pi codomain), a sort of the block. */
static uint32_t field_sort(const FieldInfo *field, uint32_t family) {
  const Core *t;
  if (field->has_sort)
    return field->sort;
  if (field->type == NULL)
    return family;
  t = field->path ? field->type->b : field->type;
  while (field->fun && t != NULL && t->kind == CORE_PI)
    t = t->b;
  return t != NULL && t->kind == CORE_OP && t->op == OP_FAMILY ? t->inst : family;
}

/* Core term `((var(fn_index) var(arity - 1)) ... var(0))` under ARITY binders. */
static const Core *fun_app_core(Machine *m, uint32_t fn_index, uint32_t arity) {
  Core *app = new_core(m, CORE_VAR);
  uint32_t j;
  if (app == NULL)
    return NULL;
  app->index = fn_index;
  for (j = 0; j < arity; j++) {
    Core *arg = new_core(m, CORE_VAR);
    Core *next = new_core(m, CORE_APP);
    if (arg == NULL || next == NULL)
      return NULL;
    arg->index = arity - 1u - j;
    next->a = app;
    next->b = arg;
    app = next;
  }
  return app;
}

/* Wraps BODY in INFO->fun_arity lambdas closing over ENV. */
static const Value *fun_wrap(Machine *m, const FieldInfo *info, const Env *env, const Core *body) {
  uint32_t arity = info->fun_arity;
  const char **names = arena_alloc(m->arena, (size_t)arity * sizeof *names);
  const Core *ft = info->type;
  uint32_t j;
  if (body == NULL || env == NULL || names == NULL)
    return names == NULL ? oom(m) : NULL;
  for (j = 0; j < arity; j++) {
    names[j] = ft != NULL && ft->kind == CORE_PI && ft->name != NULL ? ft->name : "e";
    ft = ft != NULL && ft->kind == CORE_PI ? ft->b : ft;
  }
  for (j = arity; j > 1u; j--) {
    Core *lam = new_core(m, CORE_LAM);
    if (lam == NULL)
      return NULL;
    lam->name = names[j - 1u];
    lam->b = body;
    body = lam;
  }
  return val_closure(m, VAL_LAM, names[0], NULL, env, body);
}

/* A function field K : (b1 : B1) -> ... -> (bn : Bn) -> F ps idx through a
   fold: fun b1 .. bn => fold cases... res (K b1 .. bn). */
static const Value *fold_fun_field(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const FieldInfo *info, const Value *k) {
  uint32_t target = field_sort(info, family);
  uint32_t arity = info->fun_arity;
  const Value *res = fold_res(m, target, cases, ncases);
  const Env *env = k == NULL ? NULL : env_push(m, NULL, k);
  const Core **args = arena_alloc(m->arena, ((size_t)ncases + 2u) * sizeof *args);
  Core *body = new_core(m, CORE_OP);
  Core *var;
  uint32_t i;
  if (k == NULL || res == NULL)
    return NULL;
  if (args == NULL || body == NULL)
    return args == NULL ? oom(m) : NULL;
  for (i = 0; i < ncases && env != NULL; i++) {
    env = env_push(m, env, cases[i]);
    var = new_core(m, CORE_VAR);
    if (var == NULL)
      return NULL;
    var->index = arity + (ncases - i);
    args[i] = var;
  }
  env = env == NULL ? NULL : env_push(m, env, res);
  var = new_core(m, CORE_VAR);
  if (var == NULL)
    return NULL;
  var->index = arity;
  args[ncases] = var;
  args[ncases + 1u] = fun_app_core(m, arity + ncases + 1u, arity);
  if (args[ncases + 1u] == NULL)
    return NULL;
  body->op = OP_FOLD_FAMILY;
  body->inst = target;
  body->args = args;
  body->argc = ncases + 2u;
  return fun_wrap(m, info, env, body);
}

/* A function field K : (b1 : B1) -> ... -> (bn : Bn) -> F ps idx through an
   elim: fun b1 .. bn => elim P cases... (K b1 .. bn). */
static const Value *elim_fun_field(Machine *m, uint32_t family, const Value *const *a, uint32_t n, const FieldInfo *info, const Value *k) {
  uint32_t arity = info->fun_arity;
  uint32_t keep = n - 1u;
  const Env *env = k == NULL ? NULL : env_push(m, NULL, k);
  const Core **args = arena_alloc(m->arena, (size_t)n * sizeof *args);
  Core *body = new_core(m, CORE_OP);
  Core *var;
  uint32_t i;
  if (k == NULL)
    return NULL;
  if (args == NULL || body == NULL)
    return args == NULL ? oom(m) : NULL;
  for (i = 0; i < keep && env != NULL; i++) {
    env = env_push(m, env, a[i]);
    var = new_core(m, CORE_VAR);
    if (var == NULL)
      return NULL;
    var->index = arity + (keep - 1u - i);
    args[i] = var;
  }
  args[keep] = fun_app_core(m, arity + keep, arity);
  if (args[keep] == NULL)
    return NULL;
  body->op = OP_ELIM;
  body->inst = n - 2u;
  body->field = family + 1u;
  body->args = args;
  body->argc = n;
  return fun_wrap(m, info, env, body);
}

/* CASES holds NCASES cases, then the result type RES at CASES[NCASES]. A
   block fold has the targets of its sorts at the end of the cases,
   and RES is the target of FAMILY. */
static const Value *stuck_fold(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x) {
  const Value **args = arena_alloc(m->arena, ((size_t)ncases + 2u) * sizeof *args);
  uint32_t i;
  if (args == NULL)
    return oom(m);
  for (i = 0; i < ncases; i++)
    args[i] = cases[i];
  args[ncases] = fold_res(m, family, cases, ncases);
  args[ncases + 1u] = x;
  return val_op(m, VAL_STUCK, OP_FOLD_FAMILY, family, 0, args, ncases + 2u);
}

static const Value *fold_path(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, const Value *p);
static const Value *fold_hcomp(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x);
static const Value *fold_path_field(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, uint32_t field);
static const Value *fold_square(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, const Value *s);
static const Value *kan_closure4(Machine *m, ValKind kind, ClosTag tag, uint32_t field, uint32_t argc, const Value *x, const Value *y, const Value *z, const Value *w);

/* fold case... x over a domain family: the case of the constructor of X,
   applied to its fields. A recursive field and a path field
   arrive folded. CASES holds
   NCASES cases, then the result type RES. A formal hcomp goes to
   fold_hcomp. */
static const Value *fold_family(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x) {
  const FamilyInfo *fam;
  const CtorInfo *ctor;
  const Value *acc;
  const Value *field;
  uint32_t base;
  uint32_t i;
  if (x == NULL)
    return NULL;
  switch (scrut_of(x)) {
  case SCRUT_NEUTRAL:
    return stuck_fold(m, family, cases, ncases, x);
  case SCRUT_VALUE:
    break;
  }
  if (val_is(x, OP_HCOMP) && x->argc == 4u)
    return fold_hcomp(m, family, cases, ncases, x);
  if (!val_is(x, OP_CTOR) || x->inst >= m->ctor_count || family >= m->family_count)
    return internal(m, "a fold of a value that is not in the family");
  fam = &m->families[family];
  ctor = &m->ctors[x->inst];
  /* The constructor slots of a block are contiguous. */
  base = m->families[fam->block_first].first_ctor;
  if (ctor->family != family || x->inst < base || x->inst - base >= ncases || x->argc != fam->param_count + ctor->field_count + ctor->interval_count)
    return internal(m, "a fold of a constructor of another family");
  if (ctor->interval_count > 2u)
    return internal(m, "a fold of a constructor with more than 2 interval fields");
  if (!enter(m))
    return NULL;
  acc = cases[x->inst - base];
  for (i = 0; i < ctor->field_count && acc != NULL; i++) {
    field = x->args[fam->param_count + i];
    acc = apply_value(m, acc, ctor->fields[i].recursive ? fold_family(m, field_sort(&ctor->fields[i], family), cases, ncases, field) : ctor->fields[i].fun ? fold_fun_field(m, family, cases, ncases, &ctor->fields[i], field) : ctor->fields[i].path ? fold_path_field(m, family, cases, ncases, x, i) : field);
  }
  if (ctor->interval_count == 1u && acc != NULL)
    acc = fold_path(m, family, cases, ncases, x, acc);
  if (ctor->interval_count == 2u && acc != NULL)
    acc = fold_square(m, family, cases, ncases, x, acc);
  m->depth--;
  return acc;
}

/* (case args') @ r for the path constructor value X at the interval R. P is the case at the folded fields. The ends are the folds of
   X at i0 and i1, for a neutral P. */
static const Value *fold_path(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, const Value *p) {
  const Value *ends[2];
  const Value **a;
  uint32_t i;
  int side;
  for (side = 0; side < 2; side++) {
    a = arena_alloc(m->arena, (size_t)x->argc * sizeof *a);
    if (a == NULL)
      return oom(m);
    for (i = 0; i + 1u < x->argc; i++)
      a[i] = x->args[i];
    a[x->argc - 1u] = val_iend(m, side);
    ends[side] = fold_family(m, family, cases, ncases, val_ctor(m, x->inst, a, x->argc));
    if (ends[side] == NULL)
      return NULL;
  }
  return path_apply(m, p, x->args[x->argc - 1u], ends[0], ends[1]);
}

/* The constructor value X with its 2 interval fields set to R1 and R2. At
   an end it reduces to its boundary. */
static const Value *ctor_at2(Machine *m, const Value *x, const Value *r1, const Value *r2) {
  const Value **a = arena_alloc(m->arena, (size_t)x->argc * sizeof *a);
  uint32_t i;
  if (a == NULL || r1 == NULL || r2 == NULL)
    return a == NULL ? oom(m) : NULL;
  for (i = 0; i + 2u < x->argc; i++)
    a[i] = x->args[i];
  a[x->argc - 2u] = r1;
  a[x->argc - 1u] = r2;
  return val_ctor(m, x->inst, a, x->argc);
}

/* (case args') @ r1 @ r2 for the constructor value X with 2 interval
   fields. S is the case at the folded fields, a square. For
   a neutral S, the outer ends are the folds of X at i0 and i1 in the
   first interval field, as paths in the second (CLOS_FOLD_FACE); the
   inner ends are the folds of X at r1 and i0, i1. */
static const Value *fold_square(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, const Value *s) {
  const Value *stuck = stuck_fold(m, family, cases, ncases, x);
  const Value *r1 = x->args[x->argc - 2u];
  const Value *outer[2];
  const Value *inner[2];
  int side;
  for (side = 0; side < 2; side++) {
    outer[side] = kan_closure4(m, VAL_PLAM, CLOS_FOLD_FACE, family, 3u, x, val_iend(m, side), stuck, NULL);
    inner[side] = fold_family(m, family, cases, ncases, ctor_at2(m, x, r1, val_iend(m, side)));
    if (outer[side] == NULL || inner[side] == NULL)
      return NULL;
  }
  return path_apply(m, path_apply(m, s, r1, outer[0], outer[1]), x->args[x->argc - 1u], inner[0], inner[1]);
}

/* A neutral elim over the domain family FAMILY. A holds the
   motive, the N - 2 cases and the scrutinee at A[N - 1]. */
static const Value *stuck_elim(Machine *m, uint32_t family, const Value *const *a, uint32_t n) {
  return val_op(m, VAL_STUCK, OP_ELIM, n - 2u, family + 1u, a, n);
}

/* The elim A[0 .. N - 1] at X in place of the scrutinee A[N - 1]. */
static const Value *elim_at(Machine *m, uint32_t family, const Value *const *a, uint32_t n, const Value *x) {
  const Value **b = arena_alloc(m->arena, (size_t)n * sizeof *b);
  uint32_t i;
  if (b == NULL)
    return oom(m);
  for (i = 0; i + 1u < n; i++)
    b[i] = a[i];
  b[n - 1u] = x;
  return elim_family(m, family, b, n);
}

/* (case fields) @ r for the path constructor value x = A[N - 1] at r. P is
   the case at the fields. The ends are the elims of x at i0 and i1, for a
   neutral P (as fold_path). */
static const Value *elim_path(Machine *m, uint32_t family, const Value *const *a, uint32_t n, const Value *p) {
  const Value *x = a[n - 1u];
  const Value *ends[2];
  const Value **b;
  uint32_t i;
  int side;
  for (side = 0; side < 2; side++) {
    b = arena_alloc(m->arena, (size_t)x->argc * sizeof *b);
    if (b == NULL)
      return oom(m);
    for (i = 0; i + 1u < x->argc; i++)
      b[i] = x->args[i];
    b[x->argc - 1u] = val_iend(m, side);
    ends[side] = elim_at(m, family, a, n, val_ctor(m, x->inst, b, x->argc));
    if (ends[side] == NULL)
      return NULL;
  }
  return path_apply(m, p, x->args[x->argc - 1u], ends[0], ends[1]);
}

/* (case fields) @ r1 @ r2 for the constructor value x = A[N - 1] with 2
   interval fields. S is the case at the fields, a square. The faces are
   as in fold_square, over a stuck elim of x (CLOS_FOLD_FACE). */
static const Value *elim_square(Machine *m, uint32_t family, const Value *const *a, uint32_t n, const Value *s) {
  const Value *x = a[n - 1u];
  const Value *stuck = stuck_elim(m, family, a, n);
  const Value *r1 = x->args[x->argc - 2u];
  const Value *outer[2];
  const Value *inner[2];
  int side;
  for (side = 0; side < 2; side++) {
    outer[side] = kan_closure4(m, VAL_PLAM, CLOS_FOLD_FACE, family, 3u, x, val_iend(m, side), stuck, NULL);
    inner[side] = elim_at(m, family, a, n, ctor_at2(m, x, r1, val_iend(m, side)));
    if (outer[side] == NULL || inner[side] == NULL)
      return NULL;
  }
  return path_apply(m, path_apply(m, s, r1, outer[0], outer[1]), x->args[x->argc - 1u], inner[0], inner[1]);
}

/* elim P c1 .. cn x over the domain family FAMILY. The case
   of the constructor of x takes each field, then for a recursive field its
   elim, and for a path field the elim along it (CLOS_FOLD_PATH). A path
   constructor and a squash go to elim_path and elim_square. A neutral x
   and a formal hcomp stay neutral. */
static const Value *elim_family(Machine *m, uint32_t family, const Value *const *a, uint32_t n) {
  const Value *x = a[n - 1u];
  const FamilyInfo *fam;
  const CtorInfo *ctor;
  const FieldInfo *f;
  const Value *acc;
  const Value *out;
  uint32_t p;
  uint32_t i;
  if (x == NULL)
    return NULL;
  if (blocked(m, x, OP_ELIM, n - 2u, family + 1u, a, n, &out))
    return out;
  if (val_is(x, OP_HCOMP))
    return stuck_elim(m, family, a, n);
  if (family >= m->family_count || !val_is(x, OP_CTOR) || x->inst >= m->ctor_count)
    return internal(m, "an elim of a value that is not in the family");
  fam = &m->families[family];
  ctor = &m->ctors[x->inst];
  p = fam->param_count;
  if (ctor->family != family || x->inst < fam->first_ctor || x->inst - fam->first_ctor >= n - 2u || x->argc != p + ctor->field_count + ctor->interval_count)
    return internal(m, "an elim of a constructor of another family");
  if (ctor->interval_count > 2u)
    return internal(m, "an elim of a constructor with more than 2 interval fields");
  if (!enter(m))
    return NULL;
  acc = a[1u + (x->inst - fam->first_ctor)];
  for (i = 0; i < ctor->field_count && acc != NULL; i++) {
    f = &ctor->fields[i];
    acc = apply_value(m, acc, x->args[p + i]);
    if (f->recursive && acc != NULL)
      acc = apply_value(m, acc, elim_at(m, family, a, n, x->args[p + i]));
    if (f->fun && acc != NULL)
      acc = apply_value(m, acc, elim_fun_field(m, family, a, n, f, x->args[p + i]));
    if (f->path && acc != NULL)
      acc = apply_value(m, acc, kan_closure4(m, VAL_PLAM, CLOS_FOLD_PATH, family, 4u, x->args[p + i], x->args[p + f->ends[0]], x->args[p + f->ends[1]], stuck_elim(m, family, a, n)));
  }
  if (ctor->interval_count == 1u && acc != NULL)
    acc = elim_path(m, family, a, n, acc);
  if (ctor->interval_count == 2u && acc != NULL)
    acc = elim_square(m, family, a, n, acc);
  m->depth--;
  return acc;
}

/* 1 when the step result R ends the list. *TAIL is then the end. */
static int unfold_end(Machine *m, const Value *g, uint64_t left, const Value *seed, const Value *r, const Value **tail) {
  if (val_is(r, OP_NONE)) {
    *tail = constant(m, OP_NIL);
    return 1;
  }
  switch (scrut_of(r)) {
  case SCRUT_NEUTRAL:
    *tail = make(m, VAL_STUCK, OP_UNFOLD, 0, 3, g, val_nat(m, left), seed);
    return 1;
  case SCRUT_VALUE:
    break;
  }
  if (val_is(r, OP_SOME) && (val_is(r->args[0], OP_PAIR) || scrut_of(r->args[0]) == SCRUT_NEUTRAL))
    return 0;
  *tail = internal(m, "an unfold step that is not an Option of a pair");
  return 1;
}

/* unfold g limit seed: at most LIMIT elements. */
static const Value *reduce_unfold(Machine *m, const Value *const *a, uint32_t n) {
  const Value *seed = a[2];
  const Value *out;
  const Value *r;
  const Value *tail = NULL;
  ValBuf items;
  uint64_t i;
  if (blocked(m, a[1], OP_UNFOLD, 0, 0, a, n, &out))
    return out;
  if (a[1]->kind != VAL_NAT)
    return internal(m, "an unfold limit that is not a Nat");
  buf_init(&items);
  for (i = 0; i < a[1]->nat; i++) {
    const Value *one[1];
    const Value *head;
    const Value *next;
    r = spend(m, 1) ? apply_value(m, a[0], seed) : NULL;
    if (r == NULL)
      return NULL;
    if (unfold_end(m, a[0], a[1]->nat - i, seed, r, &tail))
      return build_list(m, items.items, items.count, tail);
    one[0] = r->args[0];
    head = reduce_part(m, OP_FIRST, one, 1, OP_PAIR, 0);
    next = head == NULL ? NULL : reduce_part(m, OP_SECOND, one, 1, OP_PAIR, 1);
    if (next == NULL || !buf_push(m, &items, head))
      return NULL;
    seed = next;
  }
  return build_list(m, items.items, items.count, constant(m, OP_NIL));
}

/* Only flagYes retains a value. */
static int filter_keeps(const Value *test) {
  return val_is(test, OP_FLAG_YES);
}

static const Value *filter_option(Machine *m, const Value *const *a, uint32_t n) {
  const Value *test;
  const Value *out;
  if (!val_is(a[1], OP_SOME))
    return a[1];
  test = apply_value(m, a[0], a[1]->args[0]);
  if (test == NULL)
    return NULL;
  if (blocked(m, test, OP_FILTER, CARRIER_OPTION, 0, a, n, &out))
    return out;
  return filter_keeps(test) ? a[1] : constant(m, OP_NONE);
}

static const Value *filter_list(Machine *m, const Value *const *a) {
  const Value *test;
  Spine s;
  ValBuf kept;
  uint32_t i;
  if (!spine_of(m, a[1], &s))
    return NULL;
  buf_init(&kept);
  for (i = 0; i < s.count; i++) {
    test = apply_value(m, a[0], s.cells[i]->args[0]);
    if (test == NULL)
      return NULL;
    switch (scrut_of(test)) {
    case SCRUT_NEUTRAL:
      return build_list(m, kept.items, kept.count, make(m, VAL_STUCK, OP_FILTER, CARRIER_LIST, 2, a[0], s.cells[i], NULL));
    case SCRUT_VALUE:
      break;
    }
    if (filter_keeps(test) && !buf_push(m, &kept, s.cells[i]->args[0]))
      return NULL;
  }
  return build_list(m, kept.items, kept.count, list_tail(m, s.tail, OP_FILTER, CARRIER_LIST, a[0]));
}

static const Value *reduce_filter(Machine *m, uint32_t inst, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[1], OP_FILTER, inst, 0, a, n, &out))
    return out;
  switch ((Carrier)inst) {
  case CARRIER_OPTION:
    return filter_option(m, a, n);
  case CARRIER_LIST:
    return filter_list(m, a);
  case CARRIER_SUM:
    break;
  }
  return internal(m, "a filter with no instance");
}

/* 1 when both arguments are numbers. Else *OUT is the stuck operation. */
static int nat_args(Machine *m, Op op, const Value *const *a, uint32_t n, uint64_t *x, uint64_t *y, const Value **out) {
  if (blocked(m, a[0], op, 0, 0, a, n, out) || blocked(m, a[1], op, 0, 0, a, n, out))
    return 0;
  if (a[0]->kind != VAL_NAT || a[1]->kind != VAL_NAT) {
    *out = internal(m, "a Nat operation on a value that is not a Nat");
    return 0;
  }
  *x = a[0]->nat;
  *y = a[1]->nat;
  return 1;
}

/* 1 when x + y (ADD) or x * y is at most 2^64 - 1. The product test is a
   divide under a non-zero test: the tcc host has no 128-bit type. */
static int nat_fits(int add, uint64_t x, uint64_t y) {
  return add ? x <= UINT64_MAX - y : x == 0 || y <= UINT64_MAX / x;
}

/* natAdd a b w and natMul a b w: the Nat result. w
   is the evidence that the result fits, so an open w stays stuck. The
   checker gives the closed value fits only when the result fits. */
static const Value *nat_arith(Machine *m, Op op, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, op, a, n, &x, &y, &out) || blocked(m, a[2], op, 0, 0, a, n, &out))
    return out;
  if (!val_is(a[2], OP_FITS) || !nat_fits(op == OP_NAT_ADD, x, y))
    return internal(m, "a natAdd or natMul with evidence that does not hold");
  return val_nat(m, op == OP_NAT_ADD ? x + y : x * y);
}

/* addFits a b and mulFits a b: some fits when the result is at
   most 2^64 - 1, else none. */
static const Value *fits_of(Machine *m, Op op, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, op, a, n, &x, &y, &out))
    return out;
  return nat_fits(op == OP_ADD_FITS_OF, x, y) ? make(m, VAL_OP, OP_SOME, 0, 1, constant(m, OP_FITS), NULL, NULL) : constant(m, OP_NONE);
}

static const Value *nat_sub(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, OP_NAT_SUB, a, n, &x, &y, &out))
    return out;
  return val_nat(m, x < y ? 0 : x - y);
}

/* natDiv and natMod compute quotient and remainder. The divisor is a
   NonZero Nat, so it is not 0. */
static const Value *nat_divmod(Machine *m, Op op, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, op, a, n, &x, &y, &out))
    return out;
  if (y == 0)
    return internal(m, "a natDiv or natMod with a 0 divisor");
  return val_nat(m, op == OP_NAT_DIV ? x / y : x % y);
}

/* nonZero x: some x when x is not 0, else none.
   The NonZero value is the base value (Nat or Int). */
static const Value *nonzero_of(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[0], OP_NONZERO_OF, 0, 0, a, n, &out))
    return out;
  if (a[0]->kind == VAL_NAT)
    return a[0]->nat == 0 ? constant(m, OP_NONE) : make(m, VAL_OP, OP_SOME, 0, 1, a[0], NULL, NULL);
  return internal(m, "nonZero on a value that is not a Nat or Int");
}

/* nonZeroValue x: the base value. An open x stays stuck. */
static const Value *nonzero_value(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[0], OP_NONZERO_VALUE, 0, 0, a, n, &out))
    return out;
  return a[0];
}

/* finAdd n a b: (a + b) mod n, with no overflow. A[0] is n. */
static const Value *fin_add(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t k = 0;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, OP_FIN_ADD, a, n, &k, &x, &out))
    return out;
  if (blocked(m, a[2], OP_FIN_ADD, 0, 0, a, n, &out))
    return out;
  if (a[2]->kind != VAL_NAT)
    return internal(m, "a Fin operation on a value that is not a number");
  y = a[2]->nat;
  if (k == 0)
    return internal(m, "a Fin 0 operation");
  x %= k;
  y %= k;
  return val_nat(m, x >= k - y ? x - (k - y) : x + y);
}

/* finNeg n a: (n - a) mod n. A[0] is n. */
static const Value *fin_neg(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t k = 0;
  uint64_t x = 0;
  if (!nat_args(m, OP_FIN_NEG, a, n, &k, &x, &out))
    return out;
  if (k == 0)
    return internal(m, "a Fin 0 operation");
  x %= k;
  return val_nat(m, x == 0 ? 0 : k - x);
}

/* The finAll case term: k, body0, ..., body(n-1). Body j at the literal j;
   a neutral k keeps the full argument list. At a literal, eval_op evals
   only the body of that literal, so a literal seldom gets here. */
static const Value *fin_case(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[0], OP_FIN_CASE, 0, 0, a, n, &out))
    return out;
  if (a[0]->kind != VAL_NAT || a[0]->nat >= n - 1u)
    return internal(m, "a Fin case on a value out of range");
  return a[a[0]->nat + 1u];
}

static const Value *nat_test(Machine *m, Op op, const Value *const *a, uint32_t n) {
  const Value *out;
  uint64_t x = 0;
  uint64_t y = 0;
  if (!nat_args(m, op, a, n, &x, &y, &out))
    return out;
  return flag(m, op == OP_NAT_EQ ? x == y : x <= y);
}

static const Value *reduce_flag_if(Machine *m, const Value *const *a, uint32_t n) {
  const Value *out;
  if (blocked(m, a[0], OP_FLAG_IF, 0, 0, a, n, &out))
    return out;
  if (val_is(a[0], OP_FLAG_YES))
    return a[1];
  if (val_is(a[0], OP_FLAG_NO))
    return a[2];
  return internal(m, "a flagIf of a value that is not a Flag");
}

static const Value *reduce_proj(Machine *m, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n) {
  const Value *x = a[0];
  const Value *out;
  uint32_t at;
  if (blocked(m, x, OP_PROJ, inst, field, a, n, &out))
    return out;
  /* A formal hcomp has no fields: the projection is stuck. */
  if (val_is(x, OP_HCOMP))
    return val_op(m, VAL_STUCK, OP_PROJ, inst, field, a, n);
  if (!val_is(x, OP_CTOR) || x->inst != inst || inst >= m->ctor_count || m->ctors[inst].family >= m->family_count)
    return internal(m, "a projection of a value of the wrong family");
  at = m->families[m->ctors[inst].family].param_count + field;
  return at < x->argc ? x->args[at] : internal(m, "a projection of a missing field");
}


static uint32_t varied_arity(const Machine *m, Op op, uint32_t inst) {
  const CtorInfo *c = inst < m->ctor_count ? &m->ctors[inst] : NULL;
  const FamilyInfo *f = inst < m->family_count ? &m->families[inst] : NULL;
  if (op == OP_CTOR && c != NULL && c->family < m->family_count)
    return m->families[c->family].param_count + c->field_count + c->interval_count;
  if (op == OP_FAMILY && f != NULL)
    return f->param_count + f->index_count;
  if (op == OP_FOLD_FAMILY && f != NULL)
    return block_ctors(m, f) + (f->block_count > 1u ? f->block_count : 0u) + 2u;
  if (op == OP_ELIM)
    return inst + 2u;
  return UINT32_MAX;
}

int op_instance_arity_ok(const Machine *m, Op op, uint32_t inst, uint32_t n) {
  if ((size_t)op >= sizeof OP_ARITY)
    return 0;
  if (op == OP_TASK_CELL && inst >= TASK_CELL_COUNT)
    return 0;
  if (op == OP_SYSTEM)
    return n % 2u == 0u;
  if (op == OP_FIN_CASE)
    return n >= 2u;
  if (OP_ARITY[op] != VARIES)
    return n == (uint32_t)OP_ARITY[op];
  return n == varied_arity(m, op, inst);
}

/* The Kan operations. A line L is a path value in U, and
   L(r) is L at the interval value r. A Kan rule gives a value at once; a
   rule that needs a function of an interval value gives a closure tag. */

#define KAN_FRESH_BASE 0x20000000u
#define KAN_FRESH_MASK 0x0fffffffu
#define TRANSP_CONV_BASE 0x30000000u

static const Value *line_at(Machine *m, const Value *line, const Value *r) {
  return path_apply(m, line, r, NULL, NULL);
}

/* L at a fresh interval variable, never at i0: a neutral line can be a
   type former at i0. Eval has no level, so the Machine gives a level above
   each context level. A Kan rule reads only the head kind. */
static const Value *fresh_ivar(Machine *m) {
  uint32_t level = KAN_FRESH_BASE + (m->fresh & KAN_FRESH_MASK);
  m->fresh++;
  return val_ivar(m, level);
}

static const Value *line_head(Machine *m, const Value *line) {
  return line_at(m, line, fresh_ivar(m));
}

/* T when it is a KIND value (the former of a line at each point), else an
   internal error. */
static const Value *line_former(Machine *m, const Value *t, ValKind kind) {
  if (t == NULL || t->kind == kind)
    return t;
  return internal(m, "a line that changes its type former");
}

static const Value *kan_closure4(Machine *m, ValKind kind, ClosTag tag, uint32_t field, uint32_t argc, const Value *x, const Value *y, const Value *z, const Value *w) {
  const Value **args;
  Value *v;
  if (x == NULL || (argc > 1u && y == NULL) || (argc > 2u && z == NULL) || (argc > 3u && w == NULL))
    return NULL;
  args = arena_alloc(m->arena, 4u * sizeof *args);
  if (args == NULL)
    return oom(m);
  v = new_value(m, kind);
  if (v == NULL)
    return NULL;
  args[0] = x;
  args[1] = y;
  args[2] = z;
  args[3] = w;
  v->name = kind == VAL_PLAM ? "i" : "x";
  v->tag = tag;
  v->field = field;
  v->args = args;
  v->argc = argc;
  return v;
}

static const Value *kan_closure(Machine *m, ValKind kind, ClosTag tag, uint32_t field, uint32_t argc, const Value *x, const Value *y, const Value *z) {
  return kan_closure4(m, kind, tag, field, argc, x, y, z, NULL);
}

static const Value *transp(Machine *m, const Value *line, const Value *phi, const Value *base);
static const Value *hcomp(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base);
static const Value *hcomp_stuck(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base);
static const Value *comp(Machine *m, const Value *line, const Value *phi, const Value *sys, const Value *base);
static const Value *hfill(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base, const Value *r);
static const Value *sys_map(Machine *m, const Value *sys, ClosTag tag, uint32_t field, uint32_t extra, const Value *x, const Value *y, const Value *z);
static const Value *hcomp_pathp_at(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base, const Value *j);
static const Value *transp_pathp_at(Machine *m, const Value *line, const Value *phi, const Value *base, const Value *r);
static const Value *glue_at(Machine *m, const Value *line, const Value *r);
static const Value *glue_branch_at(Machine *m, const Value *line, const Value *keyf, uint32_t level, const Value *s);
static const Value *transp_glue(Machine *m, const Value *line, const Value *psi, const Value *u0);
static const Value *unglue_value(Machine *m, const Value *ty, const Value *g);
static const Value *glue_restrict(Machine *m, const Value *x, const Value *key);
static const Value *hcomp_glue(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base);
static const Value *hcomp_univ(Machine *m, const Value *phi, const Value *sys, const Value *base);
static const Value *domain_def(Machine *m, const char *name);

/* The part FIELD (0: witness, 1: payload) of the Sigma value U. */
static const Value *sigma_part(Machine *m, const Value *u, uint32_t field) {
  const Value *one[1];
  one[0] = u;
  return u == NULL ? NULL : reduce_part(m, field == 0u ? OP_WITNESS : OP_PAYLOAD, one, 1, OP_PACK, field);
}

static const Value *transp_stuck(Machine *m, const Value *line, const Value *phi, const Value *base) {
  return make(m, VAL_STUCK, OP_TRANSP, 0, 3, line, phi, base);
}

static const Value *not_typed(Machine *m) {
  return internal(m, "a transport of a value of the wrong type");
}

/* transp along the type argument FIELD of the data line L. */
static const Value *transp_part(Machine *m, const Value *line, uint32_t field, const Value *phi, const Value *x) {
  return transp(m, kan_closure(m, VAL_PLAM, CLOS_LINE_PART, field, 1, line, NULL, NULL), phi, x);
}

/* x'(r) = transp (fun j => A (r \/ ~j)) (phi \/ r) x: X in A(i1), moved
   back to A(r). */
static const Value *pi_back(Machine *m, const Value *line, const Value *phi, const Value *x, const Value *r) {
  return transp(m, kan_closure(m, VAL_PLAM, CLOS_PI_DOM, 0, 2, line, r, NULL), ival_join(m, phi, r), x);
}

/* a'(r) = transp (fun j => A (r /\ j)) (phi \/ ~r) u: U in A(i0), moved
   up to A(r). */
static const Value *sigma_up(Machine *m, const Value *line, const Value *phi, const Value *u, const Value *r) {
  return transp(m, kan_closure(m, VAL_PLAM, CLOS_SIGMA_DOM, 0, 2, line, r, NULL), ival_join(m, phi, ival_neg(m, r)), u);
}

/* The type of the point field FIELD of the constructor INST at the
   parameters of the family value T and the values EARLIER of the fields
   before it. The field type is over the parameters
   and the earlier fields: the field before it is index 0. */
static const Value *field_type_at(Machine *m, uint32_t inst, uint32_t field, const Value *t, const Value *const *earlier) {
  const Env *env = NULL;
  uint32_t i;
  if (t == NULL)
    return NULL;
  if (!val_is(t, OP_FAMILY) || inst >= m->ctor_count || t->inst != m->ctors[inst].family || field >= m->ctors[inst].field_count)
    return internal(m, "a line that changes its type former");
  for (i = 0; i < t->argc + field; i++) {
    env = env_push(m, env, i < t->argc ? t->args[i] : earlier[i - t->argc]);
    if (env == NULL)
      return NULL;
  }
  return eval_core(m, env, m->ctors[inst].fields[field].type);
}

/* The line of the point field FIELD of the constructor value V under
   transp L phi: L itself for a recursive field. */
static const Value *field_line(Machine *m, const Value *line, const Value *phi, const Value *v, uint32_t field) {
  return m->ctors[v->inst].fields[field].recursive ? line : kan_closure(m, VAL_PLAM, CLOS_FAMILY_FIELD, field, 3, line, v, phi);
}

/* The type at R of the point field FIELD of the constructor value V under
   transp L phi: the field type at the parameters of L(r) and
   at the fills at R of the earlier fields. The fill of field k is
   transp (fun j => line_k (r /\ j)) (phi \/ ~r) (field k of V), as
   transp_sigma moves the first part. A field type that uses no earlier
   field gets the fields of V, which it does not read. */
static const Value *family_field_at(Machine *m, const Value *line, const Value *phi, const Value *v, uint32_t field, const Value *r) {
  const Value *t = line_former(m, line_at(m, line, r), VAL_OP);
  const Value **fills;
  uint32_t p;
  uint32_t k;
  if (t == NULL)
    return NULL;
  if (!val_is(t, OP_FAMILY) || v->inst >= m->ctor_count || field >= m->ctors[v->inst].field_count || v->argc < t->argc + field)
    return internal(m, "a line that changes its type former");
  p = t->argc;
  if (!m->ctors[v->inst].fields[field].dependent)
    return field_type_at(m, v->inst, field, t, v->args + p);
  fills = arena_alloc(m->arena, ((size_t)field + 1u) * sizeof *fills);
  if (fills == NULL)
    return oom(m);
  for (k = 0; k < field; k++) {
    fills[k] = transp(m, kan_closure(m, VAL_PLAM, CLOS_LINE_MEET, 0, 2, field_line(m, line, phi, v, k), r, NULL), ival_join(m, phi, ival_neg(m, r)), v->args[p + k]);
    if (fills[k] == NULL)
      return NULL;
  }
  return field_type_at(m, v->inst, field, t, fills);
}

static const Value *prod_part(Machine *m, const Value *v, uint32_t part) {
  const Value *one[1];
  one[0] = v;
  return v == NULL ? NULL : reduce_part(m, part == 0u ? OP_FIRST : OP_SECOND, one, 1, OP_PAIR, part);
}

static const Value *kan_apply_inner(Machine *m, const Value *k, const Value *r) {
  const Value *const *a = k->args;
  const Value *t;
  switch (k->tag) {
  case CLOS_LINE_PART:
    t = line_former(m, line_at(m, a[0], r), VAL_OP);
    if (t != NULL && k->field >= t->argc)
      return internal(m, "a line that changes its type former");
    return t == NULL ? NULL : t->args[k->field];
  case CLOS_PI_DOM:
    t = line_former(m, line_at(m, a[0], ival_join(m, a[1], ival_neg(m, r))), VAL_PI);
    return t == NULL ? NULL : t->dom;
  case CLOS_SIGMA_DOM:
    t = line_former(m, line_at(m, a[0], ival_meet(m, a[1], r)), VAL_SIGMA);
    return t == NULL ? NULL : t->dom;
  case CLOS_PI_COD:
    return apply_kan_lazy(m, line_former(m, line_at(m, a[0], r), VAL_PI), kan_closure(m, VAL_PLAM, CLOS_PI_BACK, 0, 3, a[0], a[1], a[2]), r);
  case CLOS_PI_BACK:
    return pi_back(m, a[0], a[1], a[2], r);
  case CLOS_SIGMA_COD:
    return apply_kan_lazy(m, line_former(m, line_at(m, a[0], r), VAL_SIGMA), kan_closure(m, VAL_PLAM, CLOS_SIGMA_UP, 0, 3, a[0], a[1], a[2]), r);
  case CLOS_SIGMA_UP:
    return sigma_up(m, a[0], a[1], a[2], r);
  case CLOS_HFILL:
    return hfill(m, a[0], a[1], a[2], a[3], r);
  case CLOS_TRANSP_PI: {
    const Value *arg = a[2]->kind == VAL_LAM && a[2]->tag == CLOS_CORE && a[2]->body != NULL
      ? apply_kan_lazy(m, a[2], kan_closure(m, VAL_PLAM, CLOS_PI_BACK, 0, 3, a[0], a[1], r), val_iend(m, 0))
      : apply_value(m, a[2], pi_back(m, a[0], a[1], r, val_iend(m, 0)));
    return transp(m, kan_closure(m, VAL_PLAM, CLOS_PI_COD, 0, 3, a[0], a[1], r), a[1], arg);
  }
  case CLOS_CONST:
    return a[0];
  case CLOS_SYS_APP:
    return apply_value(m, closure_apply(m, a[0], r), a[1]);
  case CLOS_SYS_PAPP:
    return path_apply(m, closure_apply(m, a[0], r), a[1], a[2], a[3]);
  case CLOS_SYS_SIGMA:
    return sigma_part(m, closure_apply(m, a[0], r), k->field);
  case CLOS_SYS_PROD:
    return prod_part(m, closure_apply(m, a[0], r), k->field);
  case CLOS_SYS_APPLY: {
    const Value *br = a[2] != NULL && a[2]->kind == VAL_IVAL && a[2]->conj_count == 1u ? val_face(m, a[0], &a[2]->conj[0]) : a[0];
    t = closure_apply(m, br, r);
    if (t != NULL && a[2] != NULL && a[2]->kind == VAL_IVAL && a[2]->conj_count == 1u)
      t = val_face(m, t, &a[2]->conj[0]);
    return apply_value(m, a[1], t);
  }
  case CLOS_SYS_ARG:
    t = closure_apply(m, a[0], r);
    if (t != NULL && (t->kind != VAL_OP || k->field >= t->argc))
      return internal(m, "a system branch that changes its constructor");
    return t == NULL ? NULL : t->args[k->field];
  case CLOS_SYS_MEET:
    return closure_apply(m, a[0], ival_meet(m, a[1], r));
  case CLOS_COMP_BRANCH:
    return transp(m, kan_closure(m, VAL_PLAM, CLOS_LINE_JOIN, 0, 2, a[1], r, NULL), r, closure_apply(m, a[0], r));
  case CLOS_LINE_JOIN:
    return line_at(m, a[0], ival_join(m, a[1], r));
  case CLOS_HCOMP_PI:
    t = closure_apply(m, a[0], r);
    if (t == NULL)
      return NULL;
    return hcomp(m, t, a[1], sys_map(m, a[2], CLOS_SYS_APP, 0, 1, r, NULL, NULL), apply_value(m, a[3], r));
  case CLOS_HCOMP_PATHP:
    return hcomp_pathp_at(m, a[0], a[1], a[2], a[3], r);
  case CLOS_SIGMA_FILL_COD:
    return apply_kan_lazy(m, a[0], kan_closure4(m, VAL_PLAM, CLOS_HFILL, 0, 4, a[0]->dom, a[1], a[2], a[3]), r);
  case CLOS_TRANSP_PATHP:
    return transp_pathp_at(m, a[0], a[1], a[2], r);
  case CLOS_PATHP_LINE:
    return closure_apply(m, line_former(m, line_at(m, a[0], r), VAL_PATHP), a[1]);
  case CLOS_PATHP_END:
    t = line_former(m, line_at(m, a[0], r), VAL_PATHP);
    return t == NULL ? NULL : pathp_end(m, t, k->field);
  case CLOS_SYS_FOLD:
    if (a[1]->argc < 2u)
      return internal(m, "a fold branch without its cases");
    return fold_family(m, k->field, a[1]->args, a[1]->argc - 2u, closure_apply(m, a[0], r));
  case CLOS_FAMILY_FIELD:
    return family_field_at(m, a[0], a[2], a[1], k->field, r);
  case CLOS_SYS_TRANSP:
    return transp(m, a[1], a[2], closure_apply(m, a[0], r));
  case CLOS_LINE_MEET:
    return line_at(m, a[0], ival_meet(m, a[1], r));
  case CLOS_FOLD_PATH:
    if (a[3]->argc < 2u)
      return internal(m, "a folded path field without its cases");
    /* A stuck elim holds the motive, the cases and x. */
    if (a[3]->op == OP_ELIM)
      return elim_at(m, k->field, a[3]->args, a[3]->argc, path_apply(m, a[0], r, a[1], a[2]));
    return fold_family(m, k->field, a[3]->args, a[3]->argc - 2u, path_apply(m, a[0], r, a[1], a[2]));
  case CLOS_FOLD_FACE:
    if (a[2]->argc < 2u)
      return internal(m, "a folded face without its cases");
    if (a[2]->op == OP_ELIM)
      return elim_at(m, k->field, a[2]->args, a[2]->argc, ctor_at2(m, a[0], a[1], r));
    return fold_family(m, k->field, a[2]->args, a[2]->argc - 2u, ctor_at2(m, a[0], a[1], r));
  case CLOS_GLUE_BASE:
    t = glue_at(m, a[0], r);
    return t == NULL ? NULL : t->args[0];
  case CLOS_GLUE_T:
    return sigma_part(m, glue_branch_at(m, a[0], a[1], k->field, ival_meet(m, a[2], r)), 0);
  case CLOS_GLUE_FILL:
    t = sigma_part(m, sigma_part(m, glue_branch_at(m, a[0], a[1], k->field, r), 1), 0);
    return apply_value(m, t, transp(m, kan_closure(m, VAL_PLAM, CLOS_GLUE_T, k->field, 3, a[0], a[1], r), ival_join(m, a[2], ival_neg(m, r)), a[3]));
  case CLOS_CONTR_AT:
    return path_apply(m, apply_value(m, a[0], a[1]), r, a[2], a[1]);
  case CLOS_PATH_REV:
    return path_apply(m, a[0], ival_neg(m, r), a[1], a[2]);
  case CLOS_SYS_UNGLUE:
    return unglue_value(m, a[1], closure_apply(m, a[0], r));
  case CLOS_GLUE_HFILL:
    return apply_value(m, sigma_part(m, sigma_part(m, a[0], 1), 0), hfill(m, sigma_part(m, a[0], 0), a[1], a[2], a[3], r));
  case CLOS_SYS_RESTRICT: {
    const Value *br = a[1] != NULL && a[1]->kind == VAL_IVAL && a[1]->conj_count == 1u ? val_face(m, a[0], &a[1]->conj[0]) : a[0];
    t = closure_apply(m, br, r);
    if (t != NULL && a[1] != NULL && a[1]->kind == VAL_IVAL && a[1]->conj_count == 1u)
      t = val_face(m, t, &a[1]->conj[0]);
    return glue_restrict(m, t, a[1]);
  }
  case CLOS_EQUIV_LINE:
    return apply_value(m, apply_value(m, domain_def(m, "Equiv"), a[1]), closure_apply(m, a[0], ival_neg(m, r)));
  case CLOS_CORE:
    break;
  }
  return internal(m, "a closure with an unknown tag");
}

static const Value *kan_apply(Machine *m, const Value *k, const Value *r) {
  const Value *v;
  if (k == NULL || r == NULL || !spend(m, 1) || !enter(m))
    return NULL;
  v = kan_apply_inner(m, k, r);
  m->depth--;
  return v;
}

static const Value *transp_list(Machine *m, const Value *line, const Value *phi, const Value *base) {
  Spine sp;
  const Value **items;
  const Value *tail;
  uint32_t i;
  if (!spine_of(m, base, &sp))
    return NULL;
  items = arena_alloc(m->arena, ((size_t)sp.count + 1u) * sizeof *items);
  if (items == NULL)
    return oom(m);
  for (i = 0; i < sp.count; i++) {
    items[i] = transp_part(m, line, 0, phi, sp.cells[i]->args[0]);
    if (items[i] == NULL)
      return NULL;
  }
  tail = scrut_of(sp.tail) == SCRUT_NEUTRAL ? transp_stuck(m, line, phi, sp.tail) : sp.tail;
  return build_list(m, items, sp.count, tail);
}

/* A boundary face may use the constructor's interval fields, but not a
   family parameter that can change along transport. */
static int ctor_interval_face(const Core *t, uint32_t dimensions) {
  if (t->kind == CORE_VAR)
    return t->index < dimensions;
  if (t->kind == CORE_IZERO || t->kind == CORE_IONE)
    return 1;
  if (t->kind == CORE_INEG)
    return ctor_interval_face(t->a, dimensions);
  if (t->kind == CORE_IMEET || t->kind == CORE_IJOIN)
    return ctor_interval_face(t->a, dimensions) && ctor_interval_face(t->b, dimensions);
  return 0;
}

/* Rebuilding a path constructor commutes with its boundary when each
   branch is a recursive field: both sides transport that field along L.
   General boundary terms need a boundary correction. Until that rule is
   implemented, retain the transport rather than change its endpoints. */
static int field_transport_boundary(const CtorInfo *ctor) {
  const Core *sys = ctor->boundary;
  uint32_t k;
  if (sys == NULL)
    return 1;
  if (sys->kind != CORE_OP || sys->op != OP_SYSTEM)
    return 0;
  for (k = 0; k + 1u < sys->argc; k += 2u) {
    const Core *branch = sys->args[k + 1u];
    uint32_t index;
    if (!ctor_interval_face(sys->args[k], ctor->interval_count)
        || branch->kind != CORE_PLAM || branch->b->kind != CORE_VAR
        || branch->b->index <= ctor->interval_count)
      return 0;
    /* A branch is under one extra, unused path binder. */
    index = branch->b->index - ctor->interval_count - 1u;
    if (index >= ctor->field_count || !ctor->fields[ctor->field_count - 1u - index].recursive)
      return 0;
  }
  return 1;
}

/* L(i) = F (p i), a family with parameters. A
   constructor goes into its point fields, each along its field type at the
   parameters of L (a recursive field along L itself); the interval fields
   do not change, and the parameters are those of L(i1). A formal hcomp
   goes into its tubes and its base (CCHM):
   transp L phi (hcomp F(p i0) psi u u0)
     = hcomp F(p i1) psi (fun j => [ k -> transp L phi (u j) ]) (transp L phi u0). */
static const Value *transp_family(Machine *m, const Value *line, const Value *phi, const Value *base) {
  const Value *end = line_former(m, line_at(m, line, val_iend(m, 1)), VAL_OP);
  const CtorInfo *ctor;
  const Value **args;
  const Value *sys;
  uint32_t q;
  uint32_t i;
  if (end == NULL)
    return NULL;
  if (val_is(base, OP_HCOMP) && base->argc == 4u) {
    sys = sys_map(m, base->args[2], CLOS_SYS_TRANSP, 0, 2, line, phi, NULL);
    return sys == NULL ? NULL : hcomp(m, end, base->args[1], sys, transp(m, line, phi, base->args[3]));
  }
  if (!val_is(base, OP_CTOR) || base->inst >= m->ctor_count || !val_is(end, OP_FAMILY))
    return not_typed(m);
  ctor = &m->ctors[base->inst];
  q = end->argc + ctor->field_count;
  if (end->inst != ctor->family || base->argc != q + ctor->interval_count)
    return not_typed(m);
  if (!field_transport_boundary(ctor))
    return transp_stuck(m, line, phi, base);
  args = arena_alloc(m->arena, ((size_t)base->argc + 1u) * sizeof *args);
  if (args == NULL)
    return oom(m);
  for (i = 0; i < end->argc; i++)
    args[i] = end->args[i];
  for (i = end->argc; i < q; i++) {
    args[i] = transp(m, field_line(m, line, phi, base, i - end->argc), phi, base->args[i]);
    if (args[i] == NULL)
      return NULL;
  }
  for (i = q; i < base->argc; i++)
    args[i] = base->args[i];
  return val_ctor(m, base->inst, args, base->argc);
}

/* Rules 3, 4 and 8: L(i) is the data type FORMER at a fresh i. A
   closed type gives the base; a constructor base goes into its arguments;
   a neutral base and a domain family are stuck. */
static const Value *transp_data(Machine *m, const Value *head, const Value *line, const Value *phi, const Value *base) {
  int neutral = scrut_of(base) == SCRUT_NEUTRAL;
  switch (head->op) {
  case OP_NAT: /* A nullary base former has no path structure. */
  case OP_TEXT:
  case OP_FLAG:
  case OP_UNIT:
    return base;
  case OP_FIN:
  case OP_NONZERO:
  case OP_ADD_FITS:
  case OP_MUL_FITS: {
    const Value *at0 = line_at(m, line, val_iend(m, 0));
    uint32_t level = TRANSP_CONV_BASE + (m->depth + 1u) * 2048u;
    if (at0 == NULL)
      return NULL;
    if (conv_values(m, level, head, at0))
      return base;
    if (m->diag != NULL && m->diag->set)
      return NULL;
    break;
  }
  case OP_PROD:
    return make(m, VAL_OP, OP_PAIR, 0, 2,
                transp_part(m, line, 0, phi, prod_part(m, base, 0)),
                transp_part(m, line, 1, phi, prod_part(m, base, 1)), NULL);
  case OP_SUM:
    if (neutral)
      break;
    if (!val_is(base, OP_INL) && !val_is(base, OP_INR))
      return not_typed(m);
    return make(m, VAL_OP, base->op, 0, 1, transp_part(m, line, val_is(base, OP_INL) ? 0u : 1u, phi, base->args[0]), NULL, NULL);
  case OP_OPTION:
    if (neutral)
      break;
    if (val_is(base, OP_NONE))
      return base;
    if (!val_is(base, OP_SOME))
      return not_typed(m);
    return make(m, VAL_OP, OP_SOME, 0, 1, transp_part(m, line, 0, phi, base->args[0]), NULL, NULL);
  case OP_LIST:
    if (neutral)
      break;
    return transp_list(m, line, phi, base);
  case OP_TASK:
  case OP_DIALOG:
    /* No point inspection across a nonconstant line of task types. */
    break;
  case OP_FAMILY:
    /* Indexed fibres and sibling sorts need their own field lines. Keep
       the transport neutral until those reductions are implemented. */
    if (head->inst < m->family_count && (m->families[head->inst].index_count > 0u || m->families[head->inst].block_count > 1u))
      break;
    /* a family with no parameters is the same type at
       each point of the line by its form (not by regularity), so the base
       stays, also a neutral base or a formal hcomp. */
    if (head->inst < m->family_count && m->families[head->inst].param_count == 0u)
      return base;
    if (neutral)
      break;
    return transp_family(m, line, phi, base);
  case OP_GLUE:
    return transp_glue(m, line, phi, base);
  case OP_INTERVAL:
  case OP_UNIT_VAL:
  case OP_FLAG_YES:
  case OP_FLAG_NO:
  case OP_PAIR:
  case OP_INL:
  case OP_INR:
  case OP_NONE:
  case OP_SOME:
  case OP_NIL:
  case OP_CONS:
  case OP_PACK:
  case OP_CTOR:
  case OP_FIRST:
  case OP_SECOND:
  case OP_EITHER:
  case OP_OPTION_ELIM:
  case OP_ELIM:
  case OP_PURE:
  case OP_MAP:
  case OP_BIND:
  case OP_FOLD_NAT:
  case OP_FOLD_LIST:
  case OP_FOLD_FAMILY:
  case OP_UNFOLD:
  case OP_FILTER:
  case OP_WITNESS:
  case OP_PAYLOAD:
  case OP_NAT_ADD:
  case OP_NAT_SUB:
  case OP_NAT_EQ:
  case OP_NAT_LE:
  case OP_FLAG_IF:
  case OP_NAT_DIV:
  case OP_NAT_MOD:
  case OP_PROJ:
  case OP_TRANSP:
  case OP_SYSTEM:
  case OP_HCOMP:
  case OP_FIN_ADD:
  case OP_FIN_NEG:
  case OP_FIN_VALUE:
  case OP_APPEND:
  case OP_LENGTH:
  case OP_COMPARE:
  case OP_DECODE:
  case OP_DONE:
  case OP_THEN:
  case OP_BOTH:
  case OP_RACE:
  case OP_WATCH:
  case OP_TASK_CELL:
  case OP_DIALOG_INTRO:
  case OP_STEP:
  case OP_CONVERSE:
  case OP_WATCH_DIALOG:
  case OP_FIN_CASE:
  case OP_GLUE_ELEM:
  case OP_UNGLUE:
  case OP_NONZERO_OF:
  case OP_NONZERO_VALUE:
  case OP_FITS:
  case OP_ADD_FITS_OF:
  case OP_MUL_FITS_OF:
  case OP_NAT_MUL:
    return internal(m, "a transport along a line that is not a type");
  }
  return transp_stuck(m, line, phi, base);
}

/* Rule 6: L(i) = Sigma (x : A i) (B i x). The base goes through its
   projections, so a neutral base moves too. */
static const Value *transp_sigma(Machine *m, const Value *line, const Value *phi, const Value *base) {
  const Value *one[1];
  const Value *u;
  const Value *v;
  one[0] = base;
  u = reduce_part(m, OP_WITNESS, one, 1, OP_PACK, 0);
  v = reduce_part(m, OP_PAYLOAD, one, 1, OP_PACK, 1);
  return make(m, VAL_OP, OP_PACK, 0, 2, sigma_up(m, line, phi, u, val_iend(m, 1)), transp(m, kan_closure(m, VAL_PLAM, CLOS_SIGMA_COD, 0, 3, line, phi, u), phi, v), NULL);
}

/* transp L phi a, the rules in order. */
static const Value *transp_inner(Machine *m, const Value *line, const Value *phi, const Value *base) {
  const Value *face;
  const Value *head;
  face = face_norm(m, phi);
  if (face == NULL)
    return NULL;
  /* Rule 1: phi is true. */
  if (ival_is_end(face, 1))
    return base;
  head = line_head(m, line);
  if (head == NULL)
    return NULL;
  switch (head->kind) {
  case VAL_UNIV: /* rule 2 */
    return base;
  case VAL_OP: /* rules 3, 4, 8 */
    return transp_data(m, head, line, face, base);
  case VAL_PI: /* rule 5 */
    return kan_closure(m, VAL_LAM, CLOS_TRANSP_PI, 0, 3, line, face, base);
  case VAL_SIGMA: /* rule 6 */
    return transp_sigma(m, line, face, base);
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_LAM:
  case VAL_PLAM:
  case VAL_IVAL:
    return internal(m, "a transport along a line that is not a type");
  case VAL_PATHP: /* rule 7 */
    return kan_closure(m, VAL_PLAM, CLOS_TRANSP_PATHP, 0, 3, line, face, base);
  case VAL_VAR:
  case VAL_APP:
  case VAL_STUCK:
  case VAL_PAPP:
    break;
  }
  /* Rule 9: a neutral line. */
  return transp_stuck(m, line, face, base);
}

static const Value *transp(Machine *m, const Value *line, const Value *phi, const Value *base) {
  const Value *v;
  if (line == NULL || phi == NULL || base == NULL || !spend(m, 1) || !enter(m))
    return NULL;
  v = transp_inner(m, line, phi, base);
  m->depth--;
  return v;
}

/* hcomp, comp and hfill. A system is a
   VAL_OP OP_SYSTEM with the arguments key0, branch0, key1, branch1, ...;
   each branch is a PLAM over the tube variable. */

/* Normalize face keys, discard unreachable branches and split disjunctive
   keys into single-conjunction branches so every key is join-prime. */
static const Value *system_value(Machine *m, const Value *const *args, uint32_t argc) {
  const Value **keys;
  const Value **live;
  uint32_t k;
  uint32_t total = 0;
  uint32_t n = 0;
  keys = arena_alloc(m->arena, ((size_t)argc / 2u + 1u) * sizeof *keys);
  if (keys == NULL)
    return oom(m);
  for (k = 0; k + 1u < argc; k += 2u) {
    const Value *key = face_norm(m, args[k]);
    if (key == NULL)
      return NULL;
    keys[k / 2u] = key;
    if (key->conj_count > UINT32_MAX / 2u - total)
      return oom(m);
    total += key->conj_count;
  }
  live = arena_alloc(m->arena, ((size_t)total * 2u + 1u) * sizeof *live);
  if (live == NULL)
    return oom(m);
  for (k = 0; k + 1u < argc; k += 2u) {
    const Value *key = keys[k / 2u];
    if (key->conj_count == 1u) {
      live[n++] = key;
      live[n++] = args[k + 1u];
    } else {
      for (uint32_t j = 0; j < key->conj_count; j++) {
        const Value *part = ival_make(m, &key->conj[j], 1u);
        if (part == NULL)
          return NULL;
        live[n++] = part;
        live[n++] = args[k + 1u];
      }
    }
  }
  return val_op(m, VAL_OP, OP_SYSTEM, 0, 0, live, n);
}

/* SYS with each branch b replaced by the closure TAG of b and the EXTRA
   values X, Y, Z. The keys do not change. */
static const Value *sys_map(Machine *m, const Value *sys, ClosTag tag, uint32_t field, uint32_t extra, const Value *x, const Value *y, const Value *z) {
  const Value **args;
  uint32_t k;
  if (sys == NULL)
    return NULL;
  args = arena_alloc(m->arena, ((size_t)sys->argc + 1u) * sizeof *args);
  if (args == NULL)
    return oom(m);
  for (k = 0; k + 1u < sys->argc; k += 2u) {
    args[k] = sys->args[k];
    args[k + 1u] = kan_closure4(m, VAL_PLAM, tag, field, extra + 1u, sys->args[k + 1u], x, y, z);
  }
  return system_value(m, args, sys->argc);
}

/* SYS with one more branch KEY -> BRANCH. */
static const Value *sys_add(Machine *m, const Value *sys, const Value *key, const Value *branch) {
  const Value **args;
  uint32_t k;
  if (sys == NULL)
    return NULL;
  args = arena_alloc(m->arena, ((size_t)sys->argc + 2u) * sizeof *args);
  if (args == NULL)
    return oom(m);
  for (k = 0; k < sys->argc; k++)
    args[k] = sys->args[k];
  args[sys->argc] = key;
  args[sys->argc + 1u] = branch;
  return system_value(m, args, sys->argc + 2u);
}

static const Value *constant_line(Machine *m, const Value *v) {
  return kan_closure(m, VAL_PLAM, CLOS_CONST, 0, 1, v, NULL, NULL);
}

static const Value *hcomp_stuck(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *args[4];
  args[0] = ty;
  args[1] = phi;
  args[2] = sys;
  args[3] = base;
  return val_op(m, VAL_STUCK, OP_HCOMP, 0, 0, args, 4);
}

/* 1 when TY is a domain family with a path constructor (a HIT). */
static int hit_type(const Machine *m, const Value *ty) {
  const FamilyInfo *f;
  uint32_t k;
  if (!val_is(ty, OP_FAMILY) || ty->inst >= m->family_count)
    return 0;
  f = &m->families[ty->inst];
  for (k = 0; k < f->ctor_count; k++)
    if (f->first_ctor + k < m->ctor_count && m->ctors[f->first_ctor + k].interval_count > 0u)
      return 1;
  return 0;
}

/* hcomp at a HIT with no true key: a canonical value, never
   VAL_STUCK (conv_loop rejects VAL_OP against VAL_STUCK). There is no
   regularity, so this holds also at i0 and with a neutral base. */
static const Value *hcomp_formal(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *args[4];
  args[0] = ty;
  args[1] = phi;
  args[2] = sys;
  args[3] = base;
  return val_op(m, VAL_OP, OP_HCOMP, 0, 0, args, 4);
}

/* fun (k : I) => fold (p @ k) for the path field FIELD of the constructor
   value X. The ends of p are the fields ENDS of X. The
   closure reads the cases from a stuck fold of X. */
static const Value *fold_path_field(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x, uint32_t field) {
  const FieldInfo *f = &m->ctors[x->inst].fields[field];
  uint32_t p = m->families[family].param_count;
  return kan_closure4(m, VAL_PLAM, CLOS_FOLD_PATH, field_sort(f, family), 4u, x->args[p + field], x->args[p + f->ends[0]], x->args[p + f->ends[1]], stuck_fold(m, family, cases, ncases, x));
}

/* fold (hcomp F phi u u0) = hcomp RES phi (fun i => [ k -> fold (u i) ])
   (fold u0). CASES holds NCASES cases, then RES. The branches read the
   cases from a stuck fold of X (CLOS_SYS_FOLD). */
static const Value *fold_hcomp(Machine *m, uint32_t family, const Value *const *cases, uint32_t ncases, const Value *x) {
  const Value *pack = stuck_fold(m, family, cases, ncases, x);
  const Value *sys = pack == NULL ? NULL : sys_map(m, x->args[2], CLOS_SYS_FOLD, family, 1, pack, NULL, NULL);
  const Value *base = sys == NULL ? NULL : fold_family(m, family, cases, ncases, x->args[3]);
  return base == NULL ? NULL : hcomp(m, fold_res(m, family, cases, ncases), x->args[1], sys, base);
}

/* The index of the branch of SYS under the first true (i1) key, or
   sys->argc when no key is true. hcomp and Glue use this search. */
static uint32_t true_branch(Machine *m, const Value *sys) {
  uint32_t k;
  for (k = 0; k + 1u < sys->argc; k += 2u)
    if (ival_is_end(face_norm(m, sys->args[k]), 1))
      return k + 1u;
  return sys->argc;
}

/* phi is true, so the join of the keys is true and one key is i1: the
   result is its branch at i1. */
static const Value *hcomp_true(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  uint32_t k = true_branch(m, sys);
  if (k < sys->argc)
    return closure_apply(m, sys->args[k], val_iend(m, 1));
  return hit_type(m, ty) ? hcomp_formal(m, ty, phi, sys, base) : hcomp_stuck(m, ty, phi, sys, base);
}

/* The type of the argument FIELD of the constructor value V in the data
   type TY, or NULL. */
static const Value *data_field_type(const Value *ty, const Value *v, uint32_t field) {
  if (val_is(v, OP_PAIR) && val_is(ty, OP_PROD) && field < 2u)
    return ty->args[field];
  if ((val_is(v, OP_INL) && val_is(ty, OP_SUM)) || (val_is(v, OP_SOME) && val_is(ty, OP_OPTION)) || (val_is(v, OP_CONS) && val_is(ty, OP_LIST) && field == 0u))
    return ty->args[0];
  if (val_is(v, OP_INR) && val_is(ty, OP_SUM))
    return ty->args[1];
  return val_is(v, OP_CONS) && val_is(ty, OP_LIST) ? ty : NULL;
}

/* 1 when the branch B restricted to each conjunction of KEY at a fresh i
   has the head of V: the same literal or the same constructor. */
static int same_head_at(Machine *m, const Value *key, const Value *b, const Value *v) {
  uint32_t j;
  if (key == NULL || b == NULL || v == NULL)
    return 0;
  for (j = 0; j < key->conj_count; j++) {
    const Value *br = val_face(m, b, &key->conj[j]);
    const Value *vr = val_face(m, v, &key->conj[j]);
    const Value *x = closure_apply(m, br, fresh_ivar(m));
    if (x == NULL || vr == NULL)
      return 0;
    if (vr->kind == VAL_NAT) {
      if (x->kind != VAL_NAT || x->nat != vr->nat)
        return 0;
    } else if (vr->kind == VAL_TEXT) {
      if (x->kind != VAL_TEXT || text_order(x->text, vr->text))
        return 0;
    } else if (x->kind != VAL_OP || x->op != vr->op || x->inst != vr->inst || x->argc != vr->argc) {
      return 0;
    }
  }
  return 1;
}

/* 1 on head match, 0 on mismatch, -1 on evaluator error. */
static int same_head_sys(Machine *m, const Value *sys, const Value *base) {
  uint32_t k;
  for (k = 0; k + 1u < sys->argc; k += 2u) {
    const Value *key = face_norm(m, sys->args[k]);
    if (key == NULL)
      return -1;
    if (!ival_is_end(key, 0) && !same_head_at(m, key, sys->args[k + 1u], base))
      return m->diag->set ? -1 : 0;
  }
  return 1;
}

static const Value *hcomp_data(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base);

/* Walk OP_CONS spines iteratively so deep lists do not exhaust the C stack. */
static const Value *hcomp_list(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  ValBuf items;
  const Value *cur = base;
  const Value *cur_sys = sys;
  const Value *tail;
  buf_init(&items);
  while (val_is(cur, OP_CONS) && cur->argc == 2u) {
    int match;
    const Value *head_sys;
    const Value *elem;
    if (!spend(m, 1))
      return NULL;
    match = same_head_sys(m, cur_sys, cur);
    if (match < 0)
      return NULL;
    if (match == 0)
      break;
    head_sys = cur_sys->argc == 0u ? cur_sys : sys_map(m, cur_sys, CLOS_SYS_ARG, 0, 0, NULL, NULL, NULL);
    elem = hcomp(m, ty->args[0], phi, head_sys, cur->args[0]);
    if (elem == NULL || !buf_push(m, &items, elem))
      return NULL;
    cur_sys = cur_sys->argc == 0u ? cur_sys : sys_map(m, cur_sys, CLOS_SYS_ARG, 1, 0, NULL, NULL, NULL);
    if (cur_sys == NULL)
      return NULL;
    cur = cur->args[1];
  }
  tail = val_is(cur, OP_CONS) ? hcomp_stuck(m, ty, phi, cur_sys, cur) : hcomp_data(m, ty, phi, cur_sys, cur);
  return build_list(m, items.items, items.count, tail);
}

/* A data type: each live branch at a fresh i has the head of u0.
   A literal or a nullary constructor gives u0; a constructor with
   arguments goes into them. A neutral u0, a domain family and a head
   mismatch are stuck. */
static const Value *hcomp_data(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value **args;
  const Value *field;
  uint32_t k;
  int match;
  /* Empty composition on a discrete scalar acts on a neutral base
     exactly as on any of its closed substitutions. There is no tube. */
  if ((val_is(ty, OP_NAT) || val_is(ty, OP_FLAG) || val_is(ty, OP_TEXT)) &&
      ival_is_end(phi, 0) && sys->argc == 0u)
    return base;
  if (hit_type(m, ty))
    return hcomp_formal(m, ty, phi, sys, base);
  if (val_is(ty, OP_FAMILY) || scrut_of(base) == SCRUT_NEUTRAL ||
      (base->kind != VAL_NAT && base->kind != VAL_TEXT && base->kind != VAL_OP))
    return hcomp_stuck(m, ty, phi, sys, base);
  if (val_is(ty, OP_LIST) && val_is(base, OP_CONS) && base->argc == 2u)
    return hcomp_list(m, ty, phi, sys, base);
  match = same_head_sys(m, sys, base);
  if (match < 0)
    return NULL;
  if (match == 0)
    return hcomp_stuck(m, ty, phi, sys, base);
  if (base->kind != VAL_OP || base->argc == 0u) /* a literal is the base */
    return base;
  args = arena_alloc(m->arena, ((size_t)base->argc + 1u) * sizeof *args);
  if (args == NULL)
    return oom(m);
  for (k = 0; k < base->argc; k++) {
    field = data_field_type(ty, base, k);
    if (field == NULL)
      return hcomp_stuck(m, ty, phi, sys, base);
    args[k] = hcomp(m, field, phi, sys_map(m, sys, CLOS_SYS_ARG, k, 0, NULL, NULL, NULL), base->args[k]);
    if (args[k] == NULL)
      return NULL;
  }
  return val_op(m, VAL_OP, base->op, base->inst, base->field, args, base->argc);
}

/* Prod: both components reduce through first/second so neutral bases and
   neutral tube branches respect Prod eta. */
static const Value *hcomp_prod(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *u = prod_part(m, base, 0);
  const Value *v = prod_part(m, base, 1);
  const Value *first = sys_map(m, sys, CLOS_SYS_PROD, 0, 0, NULL, NULL, NULL);
  const Value *second = sys_map(m, sys, CLOS_SYS_PROD, 1, 0, NULL, NULL, NULL);
  return make(m, VAL_OP, OP_PAIR, 0, 2, hcomp(m, ty->args[0], phi, first, u), hcomp(m, ty->args[1], phi, second, v), NULL);
}

/* Sigma: the first part is an hcomp in A; the second part is a comp along
   i |-> B (the hfill of the first part at i). */
static const Value *hcomp_sigma(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *w;
  const Value *u = sigma_part(m, base, 0);
  const Value *v = sigma_part(m, base, 1);
  const Value *first = sys_map(m, sys, CLOS_SYS_SIGMA, 0, 0, NULL, NULL, NULL);
  const Value *second = sys_map(m, sys, CLOS_SYS_SIGMA, 1, 0, NULL, NULL, NULL);
  w = hcomp(m, ty->dom, phi, first, u);
  if (w == NULL)
    return NULL;
  return make(m, VAL_OP, OP_PACK, 0, 2, w, comp(m, kan_closure4(m, VAL_PLAM, CLOS_SIGMA_FILL_COD, 0, 4, ty, phi, first, u), phi, second, v), NULL);
}

/* PathP at j: hcomp (A j) (phi \/ ~j \/ j) [sys @ j, ~j -> a, j -> b]
   (u0 @ j), with a and b the ends of the path type. */
static const Value *hcomp_pathp_at(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base, const Value *j) {
  const Value *a = pathp_end(m, ty, 0);
  const Value *b = pathp_end(m, ty, 1);
  const Value *at = closure_apply(m, ty, j);
  const Value *nj = ival_neg(m, j);
  const Value *s;
  if (at == NULL || a == NULL || b == NULL)
    return NULL;
  s = sys_add(m, sys_add(m, sys_map(m, sys, CLOS_SYS_PAPP, 0, 3, j, a, b), nj, constant_line(m, a)), j, constant_line(m, b));
  return hcomp(m, at, ival_join(m, phi, ival_join(m, nj, j)), s, path_apply(m, base, j, a, b));
}

/* Rule 7 of transp at r: comp (fun i => L(i) at r) (phi \/ ~r \/ r)
   [phi -> p0 @ r, ~r -> the i0 end of L(i), r -> the i1 end of L(i)]
   (p0 @ r). */
static const Value *transp_pathp_at(Machine *m, const Value *line, const Value *phi, const Value *base, const Value *r) {
  const Value *nr = ival_neg(m, r);
  const Value *p;
  const Value *empty = val_op(m, VAL_OP, OP_SYSTEM, 0, 0, NULL, 0);
  const Value *s;
  if (base->kind == VAL_PLAM) {
    p = closure_apply(m, base, r);
  } else {
    const Value *t = line_former(m, line_at(m, line, val_iend(m, 0)), VAL_PATHP);
    const Value *e0 = t == NULL ? NULL : pathp_end(m, t, 0);
    const Value *e1 = e0 == NULL ? NULL : pathp_end(m, t, 1);
    p = e1 == NULL ? NULL : path_apply(m, base, r, e0, e1);
  }
  if (p == NULL || nr == NULL || empty == NULL)
    return NULL;
  s = sys_add(m, sys_add(m, sys_add(m, empty, phi, constant_line(m, p)), nr, kan_closure(m, VAL_PLAM, CLOS_PATHP_END, 0, 1, line, NULL, NULL)), r, kan_closure(m, VAL_PLAM, CLOS_PATHP_END, 1, 1, line, NULL, NULL));
  return comp(m, kan_closure(m, VAL_PLAM, CLOS_PATHP_LINE, 0, 2, line, r, NULL), ival_join(m, phi, ival_join(m, nr, r)), s, p);
}

/* hfill A phi sys u0 r = hcomp A (phi \/ ~r) [j |-> sys (r /\ j),
   ~r -> u0] u0. */
static const Value *hfill(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base, const Value *r) {
  const Value *nr = ival_neg(m, r);
  return hcomp(m, ty, ival_join(m, phi, nr), sys_add(m, sys_map(m, sys, CLOS_SYS_MEET, 0, 1, r, NULL, NULL), nr, constant_line(m, base)), base);
}

/* comp L phi sys u0 = hcomp L(i1) phi [i |-> transp (fun j => L (i \/ j))
   i (sys i)] (transp L i0 u0). */
static const Value *comp(Machine *m, const Value *line, const Value *phi, const Value *sys, const Value *base) {
  return hcomp(m, line_at(m, line, val_iend(m, 1)), phi, sys_map(m, sys, CLOS_COMP_BRANCH, 0, 1, line, NULL, NULL), transp(m, line, val_iend(m, 0), base));
}

/* hcomp A phi sys u0, the rules in order. */
static const Value *hcomp_inner(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *face;
  face = face_norm(m, phi);
  if (face == NULL)
    return NULL;
  /* In Type 0 a true key goes to hcomp_univ, so that its Glue makes the
     record that transp at Glue reads at an end. */
  if (ival_is_end(face, 1) && !(ty->kind == VAL_UNIV && ty->nat == 0u))
    return hcomp_true(m, ty, face, sys, base);
  switch (ty->kind) {
  case VAL_PI:
    return kan_closure4(m, VAL_LAM, CLOS_HCOMP_PI, 0, 4, ty, face, sys, base);
  case VAL_SIGMA:
    return hcomp_sigma(m, ty, face, sys, base);
  case VAL_PATHP:
    return kan_closure4(m, VAL_PLAM, CLOS_HCOMP_PATHP, 0, 4, ty, face, sys, base);
  case VAL_OP:
    if (val_is(ty, OP_GLUE) && ty->argc == 3u)
      return hcomp_glue(m, ty, face, sys, base);
    if (val_is(ty, OP_PROD) && ty->argc == 2u)
      return hcomp_prod(m, ty, face, sys, base);
    return hcomp_data(m, ty, face, sys, base);
  case VAL_UNIV:
    if (ty->nat == 0u)
      return hcomp_univ(m, face, sys, base);
    break;
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_LAM:
  case VAL_PLAM:
  case VAL_IVAL:
    return internal(m, "an hcomp in a value that is not a type");
  case VAL_VAR:
  case VAL_APP:
  case VAL_STUCK:
  case VAL_PAPP:
    break;
  }
  return hcomp_stuck(m, ty, face, sys, base);
}

static const Value *hcomp(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *v;
  if (ty == NULL || phi == NULL || sys == NULL || base == NULL || !spend(m, 1) || !enter(m))
    return NULL;
  v = hcomp_inner(m, ty, phi, sys, base);
  m->depth--;
  return v;
}

/* A constructor value. The boundary of a path constructor is
   over the parameters, the point fields and the interval fields, in that
   order: at a true face the value is the branch, else it is the OP_CTOR
   value. `loop i0` is `base`. A point constructor has no boundary. */
static const Value *reduce_ctor(Machine *m, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n) {
  const Env *env = NULL;
  const Value *sys;
  uint32_t i;
  uint32_t k;
  if (inst >= m->ctor_count || m->ctors[inst].boundary == NULL)
    return val_op(m, VAL_OP, OP_CTOR, inst, field, a, n);
  for (i = 0; i < n; i++) {
    env = env_push(m, env, a[i]);
    if (env == NULL)
      return NULL;
  }
  sys = eval_core(m, env, m->ctors[inst].boundary);
  if (sys == NULL)
    return NULL;
  k = true_branch(m, sys);
  return k < sys->argc ? closure_apply(m, sys->args[k], val_iend(m, 1)) : val_op(m, VAL_OP, OP_CTOR, inst, field, a, n);
}

const Value *val_ctor(Machine *m, uint32_t inst, const Value *const *a, uint32_t n) {
  return reduce_ctor(m, inst, 0, a, n);
}

/* Glue. SYS is an OP_SYSTEM value as hcomp
   stores it. A Glue branch does not use its tube variable, so the branch
   at i1 is the branch at any point. */

/* The Glue operation OP over the N arguments A, with the face at index PHI
   normalized, as hcomp stores its face. */
static const Value *glue_op(Machine *m, ValKind kind, Op op, const Value *const *a, uint32_t n, uint32_t phi) {
  const Value *args[4];
  uint32_t i;
  for (i = 0; i < n && i < 4u; i++)
    args[i] = i == phi ? face_norm(m, a[i]) : a[i];
  return val_op(m, kind, op, 0, 0, args, i);
}

/* The branch of SYS under its first true key, at i1, in *OUT. 0 when no
   key is true. */
static int glue_true(Machine *m, const Value *sys, const Value **out) {
  uint32_t k = true_branch(m, sys);
  if (k >= sys->argc)
    return 0;
  *out = line_at(m, sys->args[k], val_iend(m, 1));
  return 1;
}

/* Glue A phi sys: a true key gives T, the witness of its branch pack T e.
   Else Glue is a type. */
static const Value *reduce_glue(Machine *m, const Value *const *a, uint32_t n) {
  const Value *branch = NULL;
  const Value *t;
  const Value *raw;
  Value *out;
  GlueRec *rec;
  if (!glue_true(m, a[2], &branch))
    return glue_op(m, VAL_OP, OP_GLUE, a, n, 1);
  /* Record after the branch eval, so a nested Glue does not win. The
     result is a fresh copy of T: glue_at finds a record by pointer, and a
     cached T can be the result of two Glue values. */
  t = sigma_part(m, branch, 0);
  raw = glue_op(m, VAL_OP, OP_GLUE, a, n, 1);
  if (t == NULL)
    return NULL;
  out = arena_alloc(m->arena, sizeof *out);
  rec = arena_alloc(m->arena, sizeof *rec);
  if (out == NULL || rec == NULL)
    return oom(m);
  *out = *t;
  rec->out = out;
  rec->raw = raw;
  rec->next = m->glue_recs;
  m->glue_recs = rec;
  return out;
}

/* glue sys a (args phi, sys, a): a true key gives t, its branch. Else glue
   is canonical. */
static const Value *reduce_glue_elem(Machine *m, const Value *const *a, uint32_t n) {
  const Value *branch = NULL;
  return glue_true(m, a[1], &branch) ? branch : glue_op(m, VAL_OP, OP_GLUE_ELEM, a, n, 0);
}

/* unglue A phi sys g. A true key gives witness e
   g, with e the payload of its branch pack T e. Test this first: its
   branch type may itself be Glue, with a glue constructor for g. Else
   unglue (glue sys a) is a, and a neutral g leaves unglue stuck. */
static const Value *reduce_unglue(Machine *m, const Value *const *a, uint32_t n) {
  const Value *branch = NULL;
  if (glue_true(m, a[2], &branch))
    return apply_value(m, sigma_part(m, sigma_part(m, branch, 1), 0), a[3]);
  if (val_is(a[3], OP_GLUE_ELEM) && a[3]->argc == 3u)
    return a[3]->args[2];
  return glue_op(m, VAL_STUCK, OP_UNGLUE, a, n, 1);
}

/* unglue G at the Glue type TY (args A, phi, sys), or NULL for a NULL G. */
static const Value *unglue_value(Machine *m, const Value *ty, const Value *g) {
  const Value *ua[4];
  if (g == NULL)
    return NULL;
  ua[0] = ty->args[0];
  ua[1] = ty->args[1];
  ua[2] = ty->args[2];
  ua[3] = g;
  return reduce_unglue(m, ua, 4);
}

/* X restricted to the Glue key KEY. For a glue element X (args phi, sys,
   a), this is the branch at i1 of a system key implied by KEY.
   Else X. There is no value-level face substitution: under KEY, u0 and
   the tubes of hcomp at Glue are glue elements, not T elements. */
static const Value *glue_restrict(Machine *m, const Value *x, const Value *key) {
  const Value *sys;
  uint32_t k;
  if (x == NULL || !val_is(x, OP_GLUE_ELEM) || x->argc != 3u)
    return x;
  sys = x->args[1];
  for (k = 0; k + 1u < sys->argc; k += 2u)
    if (face_implies(m, key, sys->args[k]))
      return line_at(m, sys->args[k + 1u], val_iend(m, 1));
  return x;
}

/* hcomp at Glue A phi sys (CCHM): glue [phi_k -> hcomp T_k
   psi u u0] a1, with a1 = hcomp A (psi \/ phi) [psi -> unglue (u j), phi_k
   -> witness e_k (hfill T_k psi u u0 j)] (unglue u0). One branch for each
   key phi_k of the Glue system, as transp_glue. u and u0 are restricted
   to phi_k (glue_restrict) in the T_k parts. */
static const Value *hcomp_glue(Machine *m, const Value *ty, const Value *phi, const Value *sys, const Value *base) {
  const Value *gs = ty->args[2];
  const Value *empty = val_op(m, VAL_OP, OP_SYSTEM, 0, 0, NULL, 0);
  const Value *sys_a = empty;
  const Value **sg;
  const Value *pack;
  const Value *sys_k;
  const Value *base_k;
  const Value *ga[3];
  uint32_t j;
  uint32_t k;
  if (empty == NULL)
    return NULL;
  sg = arena_alloc(m->arena, ((size_t)gs->argc + 1u) * sizeof *sg);
  if (sg == NULL)
    return oom(m);
  for (j = 0; j + 1u < sys->argc && sys_a != NULL; j += 2u) {
    const Value *sk = sys->args[j];
    const Value *sb = sys->args[j + 1u];
    const Value *fk = NULL;
    for (k = 0; k + 1u < gs->argc; k += 2u) {
      if (face_implies(m, sk, gs->args[k])) {
        pack = line_at(m, gs->args[k + 1u], val_iend(m, 1));
        fk = sigma_part(m, sigma_part(m, pack, 1), 0);
        if (fk == NULL)
          return NULL;
        break;
      }
    }
    if (fk != NULL)
      sys_a = sys_add(m, sys_a, sk, kan_closure(m, VAL_PLAM, CLOS_SYS_APPLY, 0, 3, sb, fk, sk));
    else
      sys_a = sys_add(m, sys_a, sk, kan_closure(m, VAL_PLAM, CLOS_SYS_UNGLUE, 0, 2, sb, ty, NULL));
  }
  if (sys_a == NULL)
    return NULL;
  for (k = 0; k + 1u < gs->argc; k += 2u) {
    const Value *gk = gs->args[k];
    const Value *phi_k = face_meet(m, phi, gk);
    if (phi_k == NULL)
      return NULL;
    pack = line_at(m, gs->args[k + 1u], val_iend(m, 1));
    sys_k = empty;
    for (j = 0; j + 1u < sys->argc && sys_k != NULL; j += 2u) {
      const Value *mk = face_meet(m, sys->args[j], gk);
      if (mk == NULL)
        return NULL;
      if (!ival_is_end(mk, 0))
        sys_k = sys_add(m, sys_k, mk, kan_closure(m, VAL_PLAM, CLOS_SYS_RESTRICT, 0, 2, sys->args[j + 1u], mk, NULL));
    }
    base_k = gk->kind == VAL_IVAL && gk->conj_count == 1u ? val_face(m, base, &gk->conj[0]) : glue_restrict(m, base, gk);
    if (sys_k == NULL || base_k == NULL)
      return NULL;
    sys_a = sys_add(m, sys_a, gk, kan_closure4(m, VAL_PLAM, CLOS_GLUE_HFILL, 0, 4, pack, phi_k, sys_k, base_k));
    sg[k] = gk;
    sg[k + 1u] = constant_line(m, hcomp(m, sigma_part(m, pack, 0), phi_k, sys_k, base_k));
    if (sg[k + 1u] == NULL || sys_a == NULL)
      return NULL;
  }
  ga[0] = ty->args[1];
  ga[1] = system_value(m, sg, gs->argc);
  ga[2] = hcomp(m, ty->args[0], face_join(m, phi, ty->args[1]), sys_a, unglue_value(m, ty, base));
  if (ga[1] == NULL || ga[2] == NULL)
    return NULL;
  return reduce_glue_elem(m, ga, 3);
}

/* transp at Glue (CCHM as cubicaltt compGlue). */

/* forall i. PHI, with i the variable at LEVEL: the conjunctions of the
   face PHI that have no literal of LEVEL. */
static const Value *ival_forall(Machine *m, const Value *phi, uint32_t level) {
  IConj *cs;
  uint32_t i;
  uint32_t j;
  uint32_t k = 0;
  int has;
  if (phi == NULL)
    return NULL;
  if (phi->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  cs = arena_alloc(m->arena, ((size_t)phi->conj_count + 1u) * sizeof *cs);
  if (cs == NULL)
    return oom(m);
  for (i = 0; i < phi->conj_count; i++) {
    if (!spend(m, 1))
      return NULL;
    has = 0;
    for (j = 0; j < phi->conj[i].count; j++)
      has = has || (phi->conj[i].lits[j] >> 1u) == level;
    if (!has)
      cs[k++] = phi->conj[i];
  }
  return face_norm(m, ival_make(m, cs, k));
}

/* The interval term PHI with S in place of the variable at LEVEL. */
static const Value *ival_replace(Machine *m, const Value *phi, uint32_t level, const Value *s) {
  const Value *out;
  const Value *ns;
  const Value *t;
  uint32_t i;
  uint32_t j;
  uint32_t x;
  if (phi == NULL || s == NULL)
    return NULL;
  if (phi->kind != VAL_IVAL || s->kind != VAL_IVAL)
    return internal(m, "an interval operation on a value that is not an interval");
  out = val_iend(m, 0);
  ns = ival_neg(m, s);
  if (ns == NULL)
    return NULL;
  for (i = 0; i < phi->conj_count && out != NULL; i++) {
    if (!spend(m, 1))
      return NULL;
    t = val_iend(m, 1);
    for (j = 0; j < phi->conj[i].count && t != NULL; j++) {
      if (!spend(m, 1))
        return NULL;
      x = phi->conj[i].lits[j];
      t = ival_meet(m, t, (x >> 1u) != level ? ival_lit(m, x) : (x & 1u) != 0 ? ns : s);
    }
    out = ival_join(m, out, t);
  }
  return out;
}

/* Substitution in a face also removes inconsistent conjunctions. */
static const Value *ival_subst(Machine *m, const Value *phi, uint32_t level, const Value *s) {
  return face_norm(m, ival_replace(m, phi, level, s));
}

static const Value *val_isubst(Machine *m, const Value *v, uint32_t level, const Value *s);

/* ENV with val_isubst on each value, in *OUT. Returns 0 on an error. */
static int env_isubst(Machine *m, const Env *env, uint32_t level, const Value *s, const Env **out) {
  const Env *next_out;
  if (env == NULL) {
    *out = NULL;
    return 1;
  }
  if (!spend(m, 1) || !enter(m))
    return 0;
  if (!env_isubst(m, env->next, level, s, &next_out)) {
    m->depth--;
    return 0;
  }
  if (env->deferred != NULL && env->deferred->forced == NULL) {
    Env *ne = arena_alloc(m->arena, sizeof *ne);
    Deferred *nd = arena_alloc(m->arena, sizeof *nd);
    if (ne == NULL || nd == NULL) {
      m->depth--;
      oom(m);
      return 0;
    }
    *nd = *env->deferred;
    if (env->deferred->kan_fn != NULL) {
      nd->kan_fn = val_isubst(m, env->deferred->kan_fn, level, s);
      nd->kan_arg = nd->kan_fn == NULL ? NULL : val_isubst(m, env->deferred->kan_arg, level, s);
      if (nd->kan_arg == NULL) {
        m->depth--;
        return 0;
      }
    } else {
      if (!env_isubst(m, env->deferred->scope, level, s, &nd->scope)) {
        m->depth--;
        return 0;
      }
      if (env->deferred->observer.term != NULL &&
          !env_isubst(m, env->deferred->observer.env, level, s, &nd->observer.env)) {
        m->depth--;
        return 0;
      }
    }
    ne->value = NULL;
    ne->deferred = nd;
    ne->next = next_out;
    *out = ne;
  } else {
    const Value *base = env->deferred != NULL ? env->deferred->forced : env->value;
    const Value *v = val_isubst(m, base, level, s);
    if (v == NULL) {
      m->depth--;
      return 0;
    }
    *out = env_push(m, next_out, v);
    if (*out == NULL) {
      m->depth--;
      return 0;
    }
  }
  m->depth--;
  return 1;
}

/* V with S for the interval variable at LEVEL in each interval value,
   argument and closure env (glue_at). Nothing reduces: a system only
   drops its false keys. A NULL part (a PAPP end) stays NULL. */
static const Value *val_isubst(Machine *m, const Value *v, uint32_t level, const Value *s) {
  const Value **args;
  const Value *r = v;
  Value *out;
  uint32_t i;
  if (v == NULL || !spend(m, 1) || !enter(m))
    return NULL;
  switch (v->kind) {
  case VAL_IVAL:
    r = ival_replace(m, v, level, s);
    break;
  case VAL_UNIV:
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_VAR:
    break;
  case VAL_OP:
  case VAL_STUCK:
  case VAL_LAM:
  case VAL_PLAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_PATHP:
  case VAL_APP:
  case VAL_PAPP:
    args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
    out = arena_alloc(m->arena, sizeof *out);
    if (args == NULL || out == NULL) {
      m->depth--;
      return oom(m);
    }
    *out = *v;
    out->args = args;
    r = out;
    for (i = 0; i < v->argc && r != NULL; i++) {
      args[i] = v->args[i] == NULL ? NULL : val_isubst(m, v->args[i], level, s);
      r = v->args[i] != NULL && args[i] == NULL ? NULL : r;
    }
    if (r != NULL && v->kind == VAL_PATHP && v->path_ends != NULL) {
      PathEnds *pe = arena_alloc(m->arena, sizeof *pe);
      if (pe == NULL) {
        m->depth--;
        return oom(m);
      }
      pe->cores[0] = v->path_ends->cores[0];
      pe->cores[1] = v->path_ends->cores[1];
      pe->opaque = v->path_ends->opaque;
      pe->vals[0] = v->path_ends->vals[0] == NULL ? NULL : val_isubst(m, v->path_ends->vals[0], level, s);
      pe->vals[1] = v->path_ends->vals[1] == NULL ? NULL : val_isubst(m, v->path_ends->vals[1], level, s);
      if ((v->path_ends->vals[0] != NULL && pe->vals[0] == NULL) ||
          (v->path_ends->vals[1] != NULL && pe->vals[1] == NULL))
        r = NULL;
      out->path_ends = pe;
    }
    out->dom = r == NULL || v->dom == NULL ? v->dom : val_isubst(m, v->dom, level, s);
    out->arg = r == NULL || v->arg == NULL ? v->arg : val_isubst(m, v->arg, level, s);
    r = (v->dom != NULL && out->dom == NULL) || (v->arg != NULL && out->arg == NULL) ? NULL : r;
    if (r != NULL && v->env != NULL && !env_isubst(m, v->env, level, s, &out->env))
      r = NULL;
    if (r != NULL && v->kind == VAL_OP && v->op == OP_SYSTEM)
      r = system_value(m, args, v->argc);
    break;
  }
  m->depth--;
  return r;
}

static int env_face_val(Machine *m, const Env *env, const IConj *c, const Env **out) {
  const Env *next_out;
  if (c == NULL || c->count == 0u || env == NULL) {
    *out = env;
    return 1;
  }
  if (!spend(m, 1) || !enter(m))
    return 0;
  if (!env_face_val(m, env->next, c, &next_out)) {
    m->depth--;
    return 0;
  }
  if (env->deferred != NULL && env->deferred->forced == NULL) {
    if (env->deferred->kan_fn != NULL) {
      const Value *kf = val_face(m, env->deferred->kan_fn, c);
      const Value *ka = kf == NULL ? NULL : val_face(m, env->deferred->kan_arg, c);
      if (ka == NULL) {
        m->depth--;
        return 0;
      }
      if (next_out == env->next && kf == env->deferred->kan_fn && ka == env->deferred->kan_arg) {
        *out = env;
        m->depth--;
        return 1;
      }
      Env *ne = arena_alloc(m->arena, sizeof *ne);
      Deferred *nd = arena_alloc(m->arena, sizeof *nd);
      if (ne == NULL || nd == NULL) {
        m->depth--;
        oom(m);
        return 0;
      }
      *nd = *env->deferred;
      nd->kan_fn = kf;
      nd->kan_arg = ka;
      ne->value = NULL;
      ne->deferred = nd;
      ne->next = next_out;
      *out = ne;
    } else {
      const Env *sc;
      const Env *oe = env->deferred->observer.env;
      if (!env_face_val(m, env->deferred->scope, c, &sc)) {
        m->depth--;
        return 0;
      }
      if (env->deferred->observer.term != NULL &&
          !env_face_val(m, env->deferred->observer.env, c, &oe)) {
        m->depth--;
        return 0;
      }
      if (next_out == env->next && sc == env->deferred->scope && oe == env->deferred->observer.env) {
        *out = env;
        m->depth--;
        return 1;
      }
      Env *ne = arena_alloc(m->arena, sizeof *ne);
      Deferred *nd = arena_alloc(m->arena, sizeof *nd);
      if (ne == NULL || nd == NULL) {
        m->depth--;
        oom(m);
        return 0;
      }
      *nd = *env->deferred;
      nd->scope = sc;
      nd->observer.env = oe;
      ne->value = NULL;
      ne->deferred = nd;
      ne->next = next_out;
      *out = ne;
    }
  } else {
    const Value *base = env->deferred != NULL ? env->deferred->forced : env->value;
    const Value *v = val_face(m, base, c);
    if (v == NULL) {
      m->depth--;
      return 0;
    }
    if (next_out == env->next && v == base) {
      *out = env;
      m->depth--;
      return 1;
    }
    *out = env_push(m, next_out, v);
    if (*out == NULL) {
      m->depth--;
      return 0;
    }
  }
  m->depth--;
  return 1;
}

/* Restrict an OP/STUCK container's arguments to C without reducing the outer
   operation (for closure carriers that retain cases, ctor templates, or Glue
   metadata). */
static const Value *val_face_raw_op(Machine *m, const Value *v, const IConj *c) {
  const Value **args;
  uint32_t i;
  int changed = 0;
  if (v == NULL || (v->kind != VAL_OP && v->kind != VAL_STUCK) || v->argc == 0u)
    return val_face(m, v, c);
  args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
  if (args == NULL)
    return oom(m);
  for (i = 0; i < v->argc; i++) {
    args[i] = val_face(m, v->args[i], c);
    if (args[i] == NULL)
      return NULL;
    if (v->op == OP_GLUE && i == 1u && args[i] != v->args[i]) {
      args[i] = face_norm(m, args[i]);
      if (args[i] == NULL)
        return NULL;
    }
    if (args[i] != v->args[i])
      changed = 1;
  }
  return changed ? val_op(m, v->kind, v->op, v->inst, v->field, args, v->argc) : v;
}

static int is_raw_clos_arg(ClosTag tag, uint32_t i) {
  return (tag == CLOS_SYS_FOLD && i == 1u)
      || (tag == CLOS_FOLD_PATH && i == 3u)
      || (tag == CLOS_FOLD_FACE && (i == 0u || i == 2u))
      || (tag == CLOS_FAMILY_FIELD && i == 1u)
      || (tag == CLOS_SYS_UNGLUE && i == 1u);
}

/* Restrict V to the face conjunction C, re-reducing Glue, glue, unglue,
   systems, path constructors, and stuck eliminators whose intervals simplify. */
const Value *val_face(Machine *m, const Value *v, const IConj *c) {
  const Value **args;
  const Value *r = v;
  Value *out;
  uint32_t i;
  int changed = 0;
  if (v == NULL || c == NULL || c->count == 0u)
    return v;
  if (!spend(m, 1) || !enter(m))
    return NULL;
  switch (v->kind) {
  case VAL_IVAL:
    for (i = 0; i < c->count && r != NULL; i++)
      r = ival_face(m, r, c->lits[i] >> 1u, (c->lits[i] & 1u) == 0u);
    break;
  case VAL_UNIV:
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_VAR:
    break;
  case VAL_APP: {
    const Value *fn = val_face(m, v->dom, c);
    const Value *arg = fn == NULL ? NULL : val_face(m, v->arg, c);
    if (arg == NULL)
      r = NULL;
    else if (fn != v->dom || arg != v->arg)
      r = apply_value(m, fn, arg);
    break;
  }
  case VAL_PAPP: {
    const Value *p = val_face(m, v->dom, c);
    const Value *iv = p == NULL ? NULL : val_face(m, v->arg, c);
    const Value *e0 = iv != NULL && v->argc > 0u && v->args[0] != NULL ? val_face(m, v->args[0], c) : NULL;
    const Value *e1 = iv != NULL && v->argc > 1u && v->args[1] != NULL ? val_face(m, v->args[1], c) : NULL;
    if (iv == NULL || (v->argc > 0u && v->args[0] != NULL && e0 == NULL) ||
        (v->argc > 1u && v->args[1] != NULL && e1 == NULL))
      r = NULL;
    else if (p != v->dom || iv != v->arg ||
             (v->argc > 0u && e0 != v->args[0]) ||
             (v->argc > 1u && e1 != v->args[1]))
      r = path_apply(m, p, iv, e0, e1);
    break;
  }
  case VAL_OP:
  case VAL_STUCK:
    if (v->kind == VAL_OP && v->op == OP_SYSTEM) {
      uint32_t n = 0;
      args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
      if (args == NULL) {
        m->depth--;
        return oom(m);
      }
      for (i = 0; i + 1u < v->argc && r != NULL; i += 2u) {
        const Value *raw_key = val_face(m, v->args[i], c);
        const Value *key = raw_key == v->args[i] ? raw_key : face_norm(m, raw_key);
        if (key == NULL) {
          r = NULL;
          break;
        }
        if (ival_is_end(key, 0)) {
          changed = 1;
          continue;
        }
        args[n] = key;
        args[n + 1u] = val_face(m, v->args[i + 1u], c);
        if (args[n + 1u] == NULL) {
          r = NULL;
          break;
        }
        if (args[n] != v->args[i] || args[n + 1u] != v->args[i + 1u])
          changed = 1;
        n += 2u;
      }
      if (r != NULL && (changed || n != v->argc))
        r = system_value(m, args, n);
      break;
    }
    if (v->argc == 0u)
      break;
    args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
    if (args == NULL) {
      m->depth--;
      return oom(m);
    }
    for (i = 0; i < v->argc && r != NULL; i++) {
      args[i] = val_face(m, v->args[i], c);
      if (args[i] == NULL)
        r = NULL;
      else if (args[i] != v->args[i])
        changed = 1;
    }
    if (r != NULL && changed)
      r = reduce_op(m, v->op, v->inst, v->field, args, v->argc);
    break;
  case VAL_LAM:
  case VAL_PLAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_PATHP: {
    const Value *dom = v->dom == NULL ? NULL : val_face(m, v->dom, c);
    const Value *arg = (v->dom != NULL && dom == NULL) || v->arg == NULL ? NULL : val_face(m, v->arg, c);
    const Env *env = v->env;
    if ((v->dom != NULL && dom == NULL) || (v->arg != NULL && arg == NULL)) {
      r = NULL;
      break;
    }
    if (dom != v->dom || arg != v->arg)
      changed = 1;
    if (v->env != NULL && !env_face_val(m, v->env, c, &env)) {
      r = NULL;
      break;
    }
    if (env != v->env)
      changed = 1;
    args = NULL;
    if (v->argc > 0u) {
      args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
      if (args == NULL) {
        m->depth--;
        return oom(m);
      }
      for (i = 0; i < v->argc && r != NULL; i++) {
        args[i] = v->args[i] == NULL ? NULL
          : is_raw_clos_arg(v->tag, i) ? val_face_raw_op(m, v->args[i], c)
          : val_face(m, v->args[i], c);
        if (v->args[i] != NULL && args[i] == NULL)
          r = NULL;
        else if (args[i] != v->args[i])
          changed = 1;
      }
    }
    if (r != NULL && v->kind == VAL_PATHP && v->path_ends != NULL) {
      const Value *pe0 = v->path_ends->vals[0] == NULL ? NULL : val_face(m, v->path_ends->vals[0], c);
      const Value *pe1 = (v->path_ends->vals[0] != NULL && pe0 == NULL) || v->path_ends->vals[1] == NULL ? NULL : val_face(m, v->path_ends->vals[1], c);
      if ((v->path_ends->vals[0] != NULL && pe0 == NULL) ||
          (v->path_ends->vals[1] != NULL && pe1 == NULL)) {
        r = NULL;
      } else if (changed || pe0 != v->path_ends->vals[0] || pe1 != v->path_ends->vals[1]) {
        PathEnds *pe = arena_alloc(m->arena, sizeof *pe);
        out = arena_alloc(m->arena, sizeof *out);
        if (pe == NULL || out == NULL) {
          m->depth--;
          return oom(m);
        }
        pe->cores[0] = v->path_ends->cores[0];
        pe->cores[1] = v->path_ends->cores[1];
        pe->opaque = v->path_ends->opaque;
        pe->vals[0] = pe0;
        pe->vals[1] = pe1;
        *out = *v;
        out->args = args;
        out->dom = dom;
        out->arg = arg;
        out->env = env;
        out->path_ends = pe;
        r = out;
      }
      break;
    }
    if (r != NULL && changed) {
      out = arena_alloc(m->arena, sizeof *out);
      if (out == NULL) {
        m->depth--;
        return oom(m);
      }
      *out = *v;
      out->args = args;
      out->dom = dom;
      out->arg = arg;
      out->env = env;
      r = out;
    }
    break;
  }
  }
  m->depth--;
  return r;
}


/* The OP_GLUE value of the Glue line L at R. A true key reduces Glue to T,
   so then the record that reduce_glue makes gives A, phi and sys. */
static const Value *glue_at(Machine *m, const Value *line, const Value *r) {
  const GlueRec *h0 = m->glue_recs;
  const GlueRec *rec;
  const Value *t;
  const Value *fv;
  t = line_at(m, line, r);
  if (t == NULL)
    return NULL;
  /* Only the records of this evaluation, newest first. A reduced branch
     type can itself be Glue: the newest record for T is the outermost
     Glue that reduced to T, and it takes priority over the Glue metadata
     of T. A nested glue_at adds records but does not remove them. */
  for (rec = m->glue_recs; rec != NULL && rec != h0; rec = rec->next)
    if (rec->out == t && rec->raw != NULL)
      return rec->raw;
  if (val_is(t, OP_GLUE) && t->argc == 3u)
    return t;
  fv = fresh_ivar(m);
  t = fv == NULL ? NULL : line_at(m, line, fv);
  if (t == NULL)
    return NULL;
  if (!val_is(t, OP_GLUE) || t->argc != 3u)
    return internal(m, "a line that changes its type former");
  return val_isubst(m, t, fv->conj[0].lits[0] >> 1u, r);
}

/* The branch pack T e of the Glue line L at S whose key is KEYF at S. KEYF
   is a key at the fresh LEVEL. The system drops a false key, so a branch
   is found by its key, not by its index. */
static const Value *glue_branch_at(Machine *m, const Value *line, const Value *keyf, uint32_t level, const Value *s) {
  const Value *g = glue_at(m, line, s);
  const Value *want = ival_subst(m, keyf, level, s);
  const Value *sys;
  uint32_t k;
  if (g == NULL || want == NULL)
    return NULL;
  sys = g->args[2];
  for (k = 0; k + 1u < sys->argc; k += 2u)
    if (ival_equal(sys->args[k], want))
      return line_at(m, sys->args[k + 1u], val_iend(m, 1));
  return internal(m, "a Glue branch that changes its face");
}

/* Look up a checked domain declaration by name. */
static const Value *domain_def(Machine *m, const char *name) {
  uint32_t i;
  for (i = 0; i < m->def_count; i++)
    if (m->defs[i].name != NULL && strcmp(m->defs[i].name, name) == 0)
      return def_value(m, i);
  return internal(m, "a Kan rule that needs a domain library def that is not there");
}

/* fiber T A f y of the domain library. */
static const Value *fiber_type(Machine *m, const Value *t, const Value *a, const Value *f, const Value *y) {
  return apply_value(m, apply_value(m, apply_value(m, apply_value(m, domain_def(m, "fiber"), t), a), f), y);
}

/* hcomp in the universe (CCHM): hcomp (Type 0) psi [k -> A j]
   A0 = Glue A0 psi [k -> pack (A i1) e], with e = lineToEquiv (fun j => A
   (~j)) = transp (fun j => Equiv (A i1) (A (~j))) i0 (idEquiv (A i1)). A
   key that is i0 has no branch. */
static const Value *hcomp_univ(Machine *m, const Value *phi, const Value *sys, const Value *base) {
  const Value **sg;
  const Value *t1;
  const Value *e;
  const Value *ga[3];
  uint32_t k;
  uint32_t n = 0;
  sg = arena_alloc(m->arena, ((size_t)sys->argc + 1u) * sizeof *sg);
  if (sg == NULL)
    return oom(m);
  for (k = 0; k + 1u < sys->argc; k += 2u) {
    const Value *key = face_norm(m, sys->args[k]);
    if (key == NULL)
      return NULL;
    if (!ival_is_end(key, 0)) {
      const Value *br = key->conj_count == 1u ? val_face(m, sys->args[k + 1u], &key->conj[0]) : sys->args[k + 1u];
      if (br == NULL)
        return NULL;
      t1 = closure_apply(m, br, val_iend(m, 1));
      e = t1 == NULL ? NULL : transp(m, kan_closure(m, VAL_PLAM, CLOS_EQUIV_LINE, 0, 2, br, t1, NULL), val_iend(m, 0), apply_value(m, domain_def(m, "idEquiv"), t1));
      sg[n] = key;
      sg[n + 1u] = e == NULL ? NULL : constant_line(m, make(m, VAL_OP, OP_PACK, 0, 2, t1, e, NULL));
      if (sg[n + 1u] == NULL)
        return NULL;
      n += 2u;
    }
  }
  ga[0] = base;
  ga[1] = phi;
  ga[2] = system_value(m, sg, n);
  if (ga[2] == NULL)
    return NULL;
  return reduce_glue(m, ga, 3);
}

/* transp L psi u0 with L(i) = Glue (A i) (phi i) sys(i). Branch k has the
   key key_k and delta_k = forall i. key_k. The result is glue [key_l(i1)
   -> t1_l] a1, with t1_l and w_l from the fiber extension of branch l at
   i1, and a1 = hcomp (A i1) (phi i1 \/ psi) [key_l(i1) -> w_l @ ~j, psi ->
   a1'] a1'. */
static const Value *transp_glue(Machine *m, const Value *line, const Value *psi, const Value *u0) {
  const Value *fv = fresh_ivar(m);
  const Value *gf;
  const Value *g0;
  const Value *g1;
  const Value *gs;
  const Value *s1;
  const Value **dks;
  const Value **sg;
  const Value *ua[4];
  const Value *ga[3];
  const Value *empty = val_op(m, VAL_OP, OP_SYSTEM, 0, 0, NULL, 0);
  const Value *delta = val_iend(m, 0);
  const Value *a0;
  const Value *a1p;
  const Value *a1;
  const Value *sys_a;
  const Value *sys_r;
  const Value *sys_f;
  const Value *b;
  const Value *e;
  const Value *f;
  const Value *cl;
  const Value *center;
  const Value *contr;
  const Value *refl;
  const Value *ext;
  const Value *t1;
  const Value *fill;
  const Value *cover;
  uint32_t level;
  uint32_t k;
  uint32_t l;
  if (fv == NULL || empty == NULL)
    return NULL;
  level = fv->conj[0].lits[0] >> 1u;
  gf = glue_at(m, line, fv);
  g0 = gf == NULL ? NULL : glue_at(m, line, val_iend(m, 0));
  g1 = g0 == NULL ? NULL : glue_at(m, line, val_iend(m, 1));
  if (g1 == NULL)
    return NULL;
  gs = gf->args[2];
  s1 = g1->args[2];
  dks = arena_alloc(m->arena, ((size_t)gs->argc + 1u) * sizeof *dks);
  sg = arena_alloc(m->arena, ((size_t)s1->argc + 1u) * sizeof *sg);
  if (dks == NULL || sg == NULL)
    return oom(m);
  /* a0 = unglue u0 at i0. */
  ua[0] = g0->args[0];
  ua[1] = g0->args[1];
  ua[2] = g0->args[2];
  ua[3] = u0;
  a0 = reduce_unglue(m, ua, 4);
  /* a1' = comp A (psi \/ delta) [psi -> a0, delta_k -> witness (e_k i)
     (fill_k i)] a0. No regularity, so the psi branch stays. Each T fill
     needs the branch of u0 on delta_k, rather than its glue constructor. */
  sys_a = sys_add(m, empty, psi, constant_line(m, a0));
  for (k = 0; k + 1u < gs->argc; k += 2u) {
    dks[k] = ival_forall(m, gs->args[k], level);
    if (dks[k] == NULL)
      return NULL;
    delta = face_join(m, delta, dks[k]);
    if (!ival_is_end(dks[k], 0))
      sys_a = sys_add(m, sys_a, dks[k], kan_closure4(m, VAL_PLAM, CLOS_GLUE_FILL, level, 4, line, gs->args[k], psi, glue_restrict(m, u0, dks[k])));
  }
  cover = face_join(m, psi, delta);
  a1p = comp(m, kan_closure(m, VAL_PLAM, CLOS_GLUE_BASE, 0, 1, line, NULL, NULL), cover, sys_a, a0);
  if (a1p == NULL || cover == NULL)
    return NULL;
  refl = constant_line(m, a1p);
  /* One fiber extension for each branch l at i1. */
  sys_r = sys_add(m, empty, psi, refl);
  for (l = 0; l + 1u < s1->argc; l += 2u) {
    const Value *psi_l = face_meet(m, psi, s1->args[l]);
    const Value *delta_l = val_iend(m, 0);
    const Value *cover_l;
    if (psi_l == NULL || delta_l == NULL)
      return NULL;
    b = line_at(m, s1->args[l + 1u], val_iend(m, 1));
    e = sigma_part(m, b, 1);
    f = sigma_part(m, e, 0);
    cl = apply_value(m, sigma_part(m, e, 1), a1p);
    center = sigma_part(m, cl, 0);
    contr = sigma_part(m, cl, 1);
    sys_f = empty;
    if (!ival_is_end(psi_l, 0)) {
      const Value *u_psi = psi_l->conj_count == 1u ? val_face(m, u0, &psi_l->conj[0]) : glue_restrict(m, u0, psi_l);
      sys_f = sys_add(m, sys_f, psi_l, kan_closure(m, VAL_PLAM, CLOS_CONTR_AT, 0, 3, contr, make(m, VAL_OP, OP_PACK, 0, 2, u_psi, refl, NULL), center));
    }
    for (k = 0; k + 1u < gs->argc; k += 2u) {
      const Value *dk_l = face_meet(m, dks[k], s1->args[l]);
      if (dk_l == NULL)
        return NULL;
      if (!ival_is_end(dk_l, 0)) {
        const Value *u_dk = dk_l->conj_count == 1u ? val_face(m, u0, &dk_l->conj[0]) : glue_restrict(m, u0, dk_l);
        delta_l = face_join(m, delta_l, dk_l);
        fill = transp(m, kan_closure(m, VAL_PLAM, CLOS_GLUE_T, level, 3, line, gs->args[k], val_iend(m, 1)), psi, u_dk);
        sys_f = sys_add(m, sys_f, dk_l, kan_closure(m, VAL_PLAM, CLOS_CONTR_AT, 0, 3, contr, make(m, VAL_OP, OP_PACK, 0, 2, fill, refl, NULL), center));
      }
    }
    cover_l = face_join(m, psi_l, delta_l);
    if (cover_l == NULL || sys_f == NULL)
      return NULL;
    ext = hcomp(m, fiber_type(m, sigma_part(m, b, 0), g1->args[0], f, a1p), cover_l, sys_f, center);
    t1 = sigma_part(m, ext, 0);
    sys_r = sys_add(m, sys_r, s1->args[l], kan_closure(m, VAL_PLAM, CLOS_PATH_REV, 0, 3, sigma_part(m, ext, 1), apply_value(m, f, t1), a1p));
    sg[l] = s1->args[l];
    sg[l + 1u] = constant_line(m, t1);
    if (sg[l + 1u] == NULL || sys_r == NULL)
      return NULL;
  }
  a1 = hcomp(m, g1->args[0], face_join(m, g1->args[1], psi), sys_r, a1p);
  ga[0] = g1->args[1];
  ga[1] = system_value(m, sg, s1->argc);
  ga[2] = a1;
  if (a1 == NULL || ga[1] == NULL)
    return NULL;
  return reduce_glue_elem(m, ga, 3);
}

/* In the context S, f, x the mapper is
   fun x => pair (first x) (dialog f (second x)).
   Keep the ordinary Option map on a neutral transition. Its closure
   captures no history and does not run the next step. */
static const Value *dialog_step(Machine *m, const Value *const *a) {
  static const Core x = {.kind=CORE_VAR, .index=0};
  static const Core f = {.kind=CORE_VAR, .index=1};
  static const Core s = {.kind=CORE_VAR, .index=2};
  static const Core *const one[] = {&x};
  static const Core p = {.kind=CORE_OP, .op=OP_FIRST, .args=one, .argc=1};
  static const Core seed = {.kind=CORE_OP, .op=OP_SECOND, .args=one, .argc=1};
  static const Core *const intro[] = {&s, &f, &seed};
  static const Core rest = {.kind=CORE_OP, .op=OP_DIALOG_INTRO, .args=intro, .argc=3};
  static const Core *const pair[] = {&p, &rest};
  static const Core body = {.kind=CORE_OP, .op=OP_PAIR, .args=pair, .argc=2};
  const Value *d = a[0], *out;
  if (blocked(m, d, OP_STEP, 0, 0, a, 2, &out)) return out;
  if (!val_is(d, OP_DIALOG_INTRO)) return internal(m, "expected a Dialog");
  const Value *run = apply_value(m, d->args[1], d->args[2]);
  const Value *next = run ? apply_value(m, run, a[1]) : NULL;
  if (!next || val_is(next, OP_NONE)) return next;
  const Env *env = env_push(m, NULL, d->args[0]);
  if (!env || !(env = env_push(m, env, d->args[1]))) return NULL;
  const Value *mapper = val_closure(m, VAL_LAM, "next", NULL, env, &body);
  const Value *args[] = {mapper, next};
  return mapper ? reduce_map(m, CARRIER_OPTION, args, 2) : NULL;
}

static const Value *reduce_op(Machine *m, Op op, uint32_t inst, uint32_t field, const Value *const *a, uint32_t n) {
  if (!op_instance_arity_ok(m, op, inst, n))
    return internal(m, "an operation with the wrong number of arguments");
  switch (op) {
  case OP_APPEND:
  case OP_LENGTH:
  case OP_COMPARE:
  case OP_DECODE:
    return data_reduce(m, op, a, n);
  case OP_STEP:
    return dialog_step(m, a);
  case OP_DIALOG_INTRO:
    return task_data(m, a[0], 0) ? val_op(m, VAL_OP, op, inst, field, a, n) : NULL;
  case OP_CONVERSE:
  case OP_WATCH_DIALOG: {
    const Value *summary = op == OP_WATCH_DIALOG ? a[8] : NULL;
    if (summary && !task_data(m, summary, 0)) return NULL;
    if (a[3]->kind != VAL_NAT || a[3]->nat)
      return val_op(m, VAL_OP, op, inst, field, a, n);
    /* Zero is a pure point even for an abstract dialog. */
    const Value *nil = val_make(m, OP_NIL, 0, 0, NULL, NULL, NULL);
    const Value *ok = dialog_result(m, nil, NULL);
    if (summary) ok = val_make(m, OP_PAIR, 0, 2, ok, nil, NULL);
    return val_make(m, OP_DONE, 0, 2, dialog_result_type(m, summary), ok, NULL);
  }
  case OP_TASK_CELL:
    if (!val_is(a[0], OP_PAIR))
      return internal(m, "missing Task cell faces");
    if (ival_is_end(a[1], 0)) return a[0]->args[0];
    if (ival_is_end(a[1], 1)) return a[0]->args[1];
    return val_op(m, VAL_OP, op, inst, field, a, n);
  case OP_TASK:
  case OP_DONE:
    /* Recheck a type variable when it is instantiated, even in a
       product or path whose outermost constructor is not Task. */
    if (!task_data(m, a[0], 1)) return NULL;
    return val_op(m, VAL_OP, op, inst, field, a, n);
  case OP_THEN:
  case OP_BOTH:
  case OP_RACE:
  case OP_WATCH:
  case OP_DIALOG:
  case OP_TEXT:
  case OP_NAT:
  case OP_FIN:
  case OP_FLAG:
  case OP_UNIT:
  case OP_PROD:
  case OP_SUM:
  case OP_OPTION:
  case OP_LIST:
  case OP_INTERVAL:
  case OP_FAMILY:
  case OP_UNIT_VAL:
  case OP_FLAG_YES:
  case OP_FLAG_NO:
  case OP_PAIR:
  case OP_INL:
  case OP_INR:
  case OP_NONE:
  case OP_SOME:
  case OP_NIL:
  case OP_CONS:
  case OP_PACK:
  case OP_NONZERO:
  case OP_ADD_FITS:
  case OP_MUL_FITS:
  case OP_FITS:
    return val_op(m, VAL_OP, op, inst, field, a, n);
  case OP_CTOR:
    return reduce_ctor(m, inst, field, a, n);
  case OP_SYSTEM:
    return system_value(m, a, n);
  case OP_FIRST:
    return reduce_part(m, op, a, n, OP_PAIR, 0);
  case OP_SECOND:
    return reduce_part(m, op, a, n, OP_PAIR, 1);
  case OP_WITNESS:
    return reduce_part(m, op, a, n, OP_PACK, 0);
  case OP_PAYLOAD:
    return reduce_part(m, op, a, n, OP_PACK, 1);
  case OP_EITHER:
    return reduce_either(m, a, n);
  case OP_OPTION_ELIM:
    return reduce_option(m, a, n);
  case OP_ELIM:
    return reduce_elim(m, inst, field, a, n);
  case OP_PURE:
    return reduce_pure(m, inst, a[0]);
  case OP_MAP:
    return reduce_map(m, inst, a, n);
  case OP_BIND:
    return reduce_bind(m, inst, a, n);
  case OP_FOLD_NAT:
    return reduce_fold_nat(m, a, n);
  case OP_FOLD_LIST:
    return reduce_fold_list(m, a);
  case OP_FOLD_FAMILY:
    return fold_family(m, inst, a, n - 2u, a[n - 1u]);
  case OP_UNFOLD:
    return reduce_unfold(m, a, n);
  case OP_FILTER:
    return reduce_filter(m, inst, a, n);
  case OP_NAT_ADD:
  case OP_NAT_MUL:
    return nat_arith(m, op, a, n);
  case OP_ADD_FITS_OF:
  case OP_MUL_FITS_OF:
    return fits_of(m, op, a, n);
  case OP_NAT_SUB:
    return nat_sub(m, a, n);
  case OP_FIN_ADD:
    return fin_add(m, a, n);
  case OP_FIN_NEG:
    return fin_neg(m, a, n);
  case OP_FIN_VALUE: {
    const Value *out;
    uint64_t bound = 0;
    uint64_t idx = 0;
    if (!nat_args(m, op, a, n, &bound, &idx, &out))
      return out;
    return idx < bound ? a[1] : internal(m, "invalid finite index");
  }
  case OP_FIN_CASE:
    return fin_case(m, a, n);
  case OP_NAT_EQ:
  case OP_NAT_LE:
    return nat_test(m, op, a, n);
  case OP_NAT_DIV:
  case OP_NAT_MOD:
    return nat_divmod(m, op, a, n);
  case OP_NONZERO_OF:
    return nonzero_of(m, a, n);
  case OP_NONZERO_VALUE:
    return nonzero_value(m, a, n);
  case OP_FLAG_IF:
    return reduce_flag_if(m, a, n);
  case OP_PROJ:
    return reduce_proj(m, inst, field, a, n);
  case OP_TRANSP:
    return transp(m, a[0], a[1], a[2]);
  case OP_HCOMP:
    return hcomp(m, a[0], a[1], a[2], a[3]);
  case OP_GLUE:
    return reduce_glue(m, a, n);
  case OP_GLUE_ELEM:
    return reduce_glue_elem(m, a, n);
  case OP_UNGLUE:
    return reduce_unglue(m, a, n);
  }
  return internal(m, "an unknown operation");
}

/* Only evaluate a recursive result if the step actually demands it. */
static const Value *apply_recursive(Machine *m, const Value *fn, Observer obs,
                                    const Env *env, const Core *term) {
  if (!fn) return NULL;
  if (fn->kind == VAL_LAM && fn->tag == CLOS_CORE && fn->body) {
    const Env *extended = env_defer(m, fn->env, env, term);
    if (!extended) return NULL;
    extended->deferred->observer = obs;
    return eval_core(m, extended, fn->body);
  }
  return apply_value(m, fn, observe(m, obs, env, term));
}

/* A point case only needs its own arguments. On syntax, delay an
   ordinary recursive hypothesis. Keep the general eliminator for
   blocks, function fields, paths and squares. */
static const Core *point_case(Machine *m, const Core *c, uint32_t inst, uint32_t argc,
                              int syntax, uint32_t *skip) {
  const CtorInfo *ctor;
  const FamilyInfo *family;
  uint32_t first, offset;
  if (inst >= m->ctor_count || c->argc < 2u) return NULL;
  ctor = &m->ctors[inst];
  if (ctor->interval_count || ctor->family >= m->family_count) return NULL;
  family = &m->families[ctor->family];
  if (c->op == OP_FOLD_FAMILY && c->inst == ctor->family) {
    first = m->families[family->block_first].first_ctor;
    offset = 0;
  } else if (c->op == OP_ELIM && c->field == ctor->family + 1u) {
    first = family->first_ctor;
    offset = 1;
  } else return NULL;
  if (inst < first || inst - first >= c->argc - 2u ||
      argc != family->param_count + ctor->field_count) return NULL;
  for (uint32_t i = 0; i < ctor->field_count; ++i) {
    const FieldInfo *field = &ctor->fields[i];
    if (field->fun || field->path) return NULL;
    if (field->recursive && (!syntax || family->block_count != 1u)) return NULL;
  }
  *skip = family->param_count;
  return c->args[offset + inst - first];
}

/* In the general case keep the canonical neutral operation for conversion. */
static const Value *observed_value(Machine *m, Observer obs, const Value *x) {
  const Core *c = obs.term;
  const Value **args;
  const Core *arm;
  uint32_t skip;
  if (!x) return NULL;
  if (c->op == OP_OPTION_ELIM && val_is(x, OP_NONE))
    return eval_core(m, obs.env, c->args[0]);
  if ((c->op == OP_OPTION_ELIM && val_is(x, OP_SOME)) ||
      (c->op == OP_EITHER && (val_is(x, OP_INL) || val_is(x, OP_INR))))
    return apply_value(m, eval_core(m, obs.env, c->args[val_is(x, OP_INL) ? 0u : 1u]), x->args[0]);
  if (c->op == OP_FOLD_LIST && val_is(x, OP_NIL))
    return eval_core(m, obs.env, c->args[1]);
  if (c->op == OP_ELIM && !c->field && c->argc == 4u && (val_is(x, OP_INL) || val_is(x, OP_INR)))
    return apply_value(m, eval_core(m, obs.env, c->args[val_is(x, OP_INL) ? 1u : 2u]), x->args[0]);
  if (val_is(x, OP_CTOR) && (arm = point_case(m, c, x->inst, x->argc, 0, &skip)) != NULL) {
    const Value *v = eval_core(m, obs.env, arm);
    for (uint32_t i = skip; v && i < x->argc; ++i) v = apply_value(m, v, x->args[i]);
    return v;
  }
  args = arena_alloc(m->arena, (size_t)c->argc * sizeof *args);
  if (!args) return oom(m);
  for (uint32_t i = 0; i + 1u < c->argc; ++i) {
    args[i] = eval_core(m, obs.env, c->args[i]);
    if (!args[i]) return NULL;
  }
  args[c->argc - 1u] = x;
  return reduce_op(m, c->op, c->inst, c->field, args, c->argc);
}

static const Value *observe_inner(Machine *m, Observer obs, const Env *env, const Core *p) {
  const Core *c = obs.term;
  const Core *arm;
  uint32_t skip;
  if (!m->reads && p->kind == CORE_GLOBAL && p->index < m->def_count) {
    const DefInfo *d = &m->defs[p->index];
    if (!d->value && d->body) return observe(m, obs, NULL, d->body);
  }
  if (p->kind == CORE_VAR) {
    const Env *e = env;
    for (uint32_t i = 0; i < p->index && e; ++i) e = e->next;
    if (e && e->deferred && !e->deferred->forced && !e->deferred->opaque &&
        !e->deferred->observer.term && !e->deferred->kan_fn)
      return observe(m, obs, e->deferred->scope, e->deferred->term);
  }
  if (p->kind == CORE_APP) {
    const Value *fn = eval_core(m, env, p->a);
    if (!fn) return NULL;
    if (fn->kind == VAL_LAM && fn->tag == CLOS_CORE && fn->body) {
      const Env *args = env_defer(m, fn->env, env, p->b);
      return args ? observe(m, obs, args, fn->body) : NULL;
    }
    return observed_value(m, obs, apply_term_lazy(m, fn, env, p->b));
  }
  if (p->kind != CORE_OP) return observed_value(m, obs, eval_core(m, env, p));
  if (p->op == OP_FLAG_IF && p->argc == 3u) {
    const Value *test = eval_core(m, env, p->args[0]);
    if (!test) return NULL;
    if (val_is(test, OP_FLAG_YES) || val_is(test, OP_FLAG_NO))
      return observe(m, obs, env, p->args[val_is(test, OP_FLAG_YES) ? 1 : 2]);
    /* Project before materializing either record in executable code.
       Keep conversion and the shape checks for runtime folds intact. */
    if (m->specializing && c->argc == 1u && scrut_of(test) == SCRUT_NEUTRAL) {
      const Value *yes = observe(m, obs, env, p->args[1]);
      const Value *no = yes ? observe(m, obs, env, p->args[2]) : NULL;
      return make(m, VAL_STUCK, OP_FLAG_IF, 0, 3, test, yes, no);
    }
  }
  if (p->argc == 2u &&
      ((p->op == OP_PAIR && (c->op == OP_FIRST || c->op == OP_SECOND)) ||
       (p->op == OP_PACK && (c->op == OP_WITNESS || c->op == OP_PAYLOAD))))
    return eval_core(m, env, p->args[c->op == OP_SECOND || c->op == OP_PAYLOAD]);
  if (p->op == OP_CTOR && c->op == OP_PROJ && p->inst == c->inst && p->inst < m->ctor_count) {
    const CtorInfo *ctor = &m->ctors[p->inst];
    if (!ctor->interval_count && c->field < ctor->field_count) {
      size_t k = (size_t)m->families[ctor->family].param_count + c->field;
      if (k < p->argc) return eval_core(m, env, p->args[k]);
    }
  }
  if (c->op == OP_FOLD_LIST && p->op == OP_CONS && p->argc == 2u) {
    const Value *step = eval_core(m, obs.env, c->args[0]);
    const Value *at_head = apply_term_lazy(m, step, env, p->args[0]);
    return apply_recursive(m, at_head, obs, env, p->args[1]);
  }
  if (c->op == OP_ELIM && !c->field && c->argc == 4u && p->argc == 1u &&
      (p->op == OP_INL || p->op == OP_INR)) {
    const Value *fn = eval_core(m, obs.env, c->args[p->op == OP_INL ? 1u : 2u]);
    return apply_term_lazy(m, fn, env, p->args[0]);
  }
  if (p->argc == 1u &&
      ((c->op == OP_OPTION_ELIM && p->op == OP_SOME) ||
       (c->op == OP_EITHER && (p->op == OP_INL || p->op == OP_INR)))) {
    const Value *fn = eval_core(m, obs.env, c->args[p->op == OP_INL ? 0u : 1u]);
    return apply_term_lazy(m, fn, env, p->args[0]);
  }
  if (p->op == OP_CTOR && (arm = point_case(m, c, p->inst, p->argc, 1, &skip)) != NULL) {
    const Value *v = eval_core(m, obs.env, arm);
    for (uint32_t i = skip; v && i < p->argc; ++i) {
      int rec = m->ctors[p->inst].fields[i - skip].recursive;
      if (!rec || c->op == OP_ELIM) v = apply_term_lazy(m, v, env, p->args[i]);
      if (rec) v = apply_recursive(m, v, obs, env, p->args[i]);
    }
    return v;
  }
  return observed_value(m, obs, eval_core(m, env, p));
}

static const Value *observe(Machine *m, Observer obs, const Env *env, const Core *p) {
  const Value *v;
  if (!p || !spend(m, 1) || !enter(m)) return NULL;
  v = observe_inner(m, obs, env, p);
  --m->depth;
  return v;
}

static const Value *eval_op(Machine *m, const Env *env, const Core *c) {
  const Value **args;
  if ((c->argc == 1u && (c->op == OP_FIRST || c->op == OP_SECOND || c->op == OP_WITNESS ||
                        c->op == OP_PAYLOAD || c->op == OP_PROJ)) ||
      (c->argc == 3u && (c->op == OP_OPTION_ELIM || c->op == OP_EITHER || c->op == OP_FOLD_LIST)) ||
      (c->argc >= 2u && (c->op == OP_FOLD_FAMILY || c->op == OP_ELIM))) {
    Observer obs = {c, env};
    return observe(m, obs, env, c->args[c->argc - 1u]);
  }
  args = arena_alloc(m->arena, ((size_t)c->argc + 1u) * sizeof *args);
  if (!args) return oom(m);
  if (c->argc == 3u && c->op == OP_FOLD_NAT) {
    args[2] = eval_core(m, env, c->args[2]);
    if (!args[2]) return NULL;
    if (args[2]->kind == VAL_NAT) {
      uint64_t n = args[2]->nat;
      if (!n) return eval_core(m, env, c->args[1]);
      args[0] = eval_core(m, env, c->args[0]);
      if (!args[0] || !spend(m, 1)) return NULL;
      args[1] = apply_term_lazy(m, args[0], env, c->args[1]);
      args[2] = val_nat(m, n - 1u);
      if (!args[1] || !args[2]) return NULL;
      return reduce_fold_nat(m, args, 3u);
    }
  }
  for (uint32_t i = 0; i < c->argc; i++) {
    if (!args[i]) args[i] = eval_core(m, env, c->args[i]);
    if (!args[i]) return NULL;
    if (i == 0 && c->op == OP_FLAG_IF && c->argc == 3u) {
      if (val_is(args[0], OP_FLAG_YES)) return eval_core(m, env, c->args[1]);
      if (val_is(args[0], OP_FLAG_NO)) return eval_core(m, env, c->args[2]);
    }
    if (i == 0 && c->op == OP_FIN_CASE && args[0]->kind == VAL_NAT)
      return args[0]->nat < c->argc - 1u ? eval_core(m, env, c->args[args[0]->nat + 1u]) :
             internal(m, "a Fin case on a value out of range");
  }
  return reduce_op(m, c->op, c->inst, c->field, args, c->argc);
}

static const Value *eval_pathp(Machine *m, const Env *env, const Core *c) {
  PathEnds *pe = arena_alloc(m->arena, sizeof *pe);
  Value *v;
  if (pe == NULL)
    return oom(m);
  v = (Value *)val_closure(m, VAL_PLAM, c->name, NULL, env, c->b);
  if (v == NULL)
    return NULL;
  pe->cores[0] = c->args[0];
  pe->cores[1] = c->args[1];
  pe->vals[0] = NULL;
  pe->vals[1] = NULL;
  pe->opaque = m->in_def > 0u;
  v->kind = VAL_PATHP;
  v->path_ends = pe;
  return v;
}

static const Value *eval_inner(Machine *m, const Env *env, const Core *c) {
  switch (c->kind) {
  case CORE_VAR:
    return env_lookup(m, env, c->index);
  case CORE_GLOBAL:
    return def_value(m, c->index);
  case CORE_NAT:
    return val_nat(m, c->nat);
  case CORE_TEXT:
    return val_text(m, c->text);
  case CORE_UNIV:
    return val_univ(m, c->nat);
  case CORE_LAM:
    return val_closure(m, VAL_LAM, c->name, NULL, env, c->b);
  case CORE_PI:
    return val_closure(m, VAL_PI, c->name, eval_core(m, env, c->a), env, c->b);
  case CORE_SIGMA:
    return val_closure(m, VAL_SIGMA, c->name, eval_core(m, env, c->a), env, c->b);
  case CORE_APP:
    return apply_term_lazy(m, eval_core(m, env, c->a), env, c->b);
  case CORE_OP:
    return eval_op(m, env, c);
  case CORE_PLAM:
    return val_closure(m, VAL_PLAM, c->name, NULL, env, c->b);
  case CORE_PATHP:
    return eval_pathp(m, env, c);
  case CORE_PAPP: {
    const Value *r = eval_core(m, env, c->b);
    const Value *p;
    const Value *e0;
    const Value *e1;
    if (!r) return NULL;
    /* A literal endpoint is already canonical. A line of types still
       needs its path body, since Glue preserves its face information. */
    for (unsigned k = 0; k < 2; k++)
      if (ival_is_end(r, k) && c->args[k] && c->args[k]->kind == CORE_NAT)
        return eval_core(m, env, c->args[k]);
    p = eval_core(m, env, c->a);
    e0 = p != NULL && c->args[0] != NULL ? eval_core(m, env, c->args[0]) : NULL;
    e1 = p != NULL && (c->args[0] == NULL || e0 != NULL) && c->args[1] != NULL ? eval_core(m, env, c->args[1]) : NULL;
    if (p == NULL || (c->args[0] != NULL && e0 == NULL) || (c->args[1] != NULL && e1 == NULL))
      return NULL;
    return path_apply(m, p, r, e0, e1);
  }
  case CORE_IZERO:
    return val_iend(m, 0);
  case CORE_IONE:
    return val_iend(m, 1);
  case CORE_INEG:
    return ival_neg(m, eval_core(m, env, c->a));
  case CORE_IMEET:
    return ival_meet(m, eval_core(m, env, c->a), eval_core(m, env, c->b));
  case CORE_IJOIN:
    return ival_join(m, eval_core(m, env, c->a), eval_core(m, env, c->b));
  }
  return internal(m, "an unknown core term");
}

const Value *eval_core(Machine *m, const Env *env, const Core *c) {
  const Value *v;
  if (c == NULL || !spend(m, 1) || !enter(m))
    return NULL;
  v = eval_inner(m, env, c);
  m->depth--;
  return v;
}

/* Eta: a function is equal to G when the two agree on a fresh variable. */
static int conv_fun(Machine *m, uint32_t level, const Value *a, const Value *b) {
  const Value *x = val_var(m, level);
  return conv_values(m, level + 1u, apply_value(m, a, x), apply_value(m, b, x));
}

static int conv_binder(Machine *m, uint32_t level, const Value *a, const Value *b) {
  const Value *x = val_var(m, level);
  return conv_values(m, level, a->dom, b->dom) && conv_values(m, level + 1u, closure_apply(m, a, x), closure_apply(m, b, x));
}

/* Path eta. A path is equal to Q when the two agree at a fresh
   interval variable. A neutral Q there is a VAL_PAPP with no ends. */
static int conv_path(Machine *m, uint32_t level, const Value *a, const Value *b) {
  const Value *i = val_ivar(m, level);
  const Value *at_a = a->kind == VAL_PLAM ? closure_apply(m, a, i) : path_apply(m, a, i, NULL, NULL);
  const Value *at_b = b->kind == VAL_PLAM ? closure_apply(m, b, i) : path_apply(m, b, i, NULL, NULL);
  return conv_values(m, level + 1u, at_a, at_b);
}

/* Two path types: the lines at a fresh interval variable and both ends. */
static int conv_pathp(Machine *m, uint32_t level, const Value *a, const Value *b) {
  const Value *i = val_ivar(m, level);
  return conv_values(m, level + 1u, closure_apply(m, a, i), closure_apply(m, b, i))
      && conv_values(m, level, pathp_end(m, a, 0), pathp_end(m, b, 0))
      && conv_values(m, level, pathp_end(m, a, 1), pathp_end(m, b, 1));
}

static int same_head(const Value *a, const Value *b) {
  return a->op == b->op && a->inst == b->inst && a->field == b->field && a->argc == b->argc;
}

/* Product and Sigma eta compare a pair with the projections of a neutral. */
static int conv_pair(Machine *m, uint32_t level, const Value *pair, const Value *neutral) {
  Op first = pair->op == OP_PAIR ? OP_FIRST : OP_WITNESS;
  Op second = pair->op == OP_PAIR ? OP_SECOND : OP_PAYLOAD;
  return conv_values(m, level, pair->args[0], make(m, VAL_STUCK, first, 0, 1, neutral, NULL, NULL))
      && conv_values(m, level, pair->args[1], make(m, VAL_STUCK, second, 0, 1, neutral, NULL, NULL));
}

/* Compare branch A_BR and B_BR restricted to every conjunction of MEET. */
static int conv_branch_on(Machine *m, uint32_t level, const Value *meet, const Value *a_br, const Value *b_br) {
  uint32_t k;
  for (k = 0; k < meet->conj_count; k++) {
    const Value *ar = val_face(m, a_br, &meet->conj[k]);
    const Value *br = val_face(m, b_br, &meet->conj[k]);
    if (!conv_values(m, level, ar, br))
      return 0;
  }
  return 1;
}

/* Fast path when two systems have identical keys in the same order: avoids
   checking both directions (which is 2^d on nested systems). Returns 1 if
   identical, 0 if keys differ or mismatch (falling back to two-sided check),
   or -1 on evaluator diagnostic. */
static int conv_system_exact(Machine *m, uint32_t level, const Value *a, const Value *b) {
  uint32_t i;
  if (a->argc != b->argc)
    return 0;
  for (i = 0; i + 1u < a->argc; i += 2u)
    if (!ival_equal(a->args[i], b->args[i]))
      return 0;
  for (i = 0; i + 1u < a->argc; i += 2u) {
    if (!conv_branch_on(m, level, a->args[i], a->args[i + 1u], b->args[i + 1u]))
      return m->diag->set ? -1 : 0;
  }
  return 1;
}

/* Equal branches may cover a face in a different order or subdivision. */
static int conv_system(Machine *m, uint32_t level, const Value *a, const Value *b) {
  const Value *cover;
  uint32_t i;
  uint32_t j;
  for (i = 0; i + 1u < a->argc; i += 2u) {
    int covered = 0;
    /* Fast path: exact key match covers a->args[i] in one check. */
    if (i + 1u < b->argc && ival_equal(a->args[i], b->args[i]) &&
        conv_branch_on(m, level, a->args[i], a->args[i + 1u], b->args[i + 1u]))
      continue;
    if (m->diag->set)
      return 0;
    for (j = 0; j + 1u < b->argc; j += 2u) {
      if (j != i && ival_equal(a->args[i], b->args[j]) &&
          conv_branch_on(m, level, a->args[i], a->args[i + 1u], b->args[j + 1u])) {
        covered = 1;
        break;
      }
      if (m->diag->set)
        return 0;
    }
    if (covered)
      continue;
    cover = val_iend(m, 0);
    for (j = 0; j + 1u < b->argc; j += 2u) {
      const Value *meet = face_meet(m, a->args[i], b->args[j]);
      if (meet == NULL)
        return 0;
      if (ival_is_end(meet, 0))
        continue;
      if (conv_branch_on(m, level, meet, a->args[i + 1u], b->args[j + 1u])) {
        cover = face_join(m, cover, meet);
        if (face_implies(m, a->args[i], cover)) {
          covered = 1;
          break;
        }
      }
      if (m->diag->set)
        return 0;
    }
    if (!covered && !face_implies(m, a->args[i], cover))
      return 0;
  }
  return 1;
}

/* The last argument of an operation is compared in the loop, so a long
   list does not nest. */
static int conv_loop(Machine *m, uint32_t level, const Value *a, const Value *b) {
  uint32_t i;
  while (a != NULL && b != NULL && spend(m, 1)) {
    if (a == b)
      return 1;
    if (a->kind == VAL_LAM || b->kind == VAL_LAM)
      return (a->kind == VAL_LAM || scrut_of(a) == SCRUT_NEUTRAL)
          && (b->kind == VAL_LAM || scrut_of(b) == SCRUT_NEUTRAL)
          && conv_fun(m, level, a, b);
    if (a->kind == VAL_PLAM || b->kind == VAL_PLAM)
      return (a->kind == VAL_PLAM || scrut_of(a) == SCRUT_NEUTRAL)
          && (b->kind == VAL_PLAM || scrut_of(b) == SCRUT_NEUTRAL)
          && conv_path(m, level, a, b);
    if ((val_is(a, OP_PAIR) || val_is(a, OP_PACK)) && scrut_of(b) == SCRUT_NEUTRAL)
      return conv_pair(m, level, a, b);
    if ((val_is(b, OP_PAIR) || val_is(b, OP_PACK)) && scrut_of(a) == SCRUT_NEUTRAL)
      return conv_pair(m, level, b, a);
    if (a->kind != b->kind)
      return 0;
    switch (a->kind) {
    case VAL_TEXT:
      return text_order(a->text, b->text) == 0;
    case VAL_NAT:
    case VAL_UNIV:
    case VAL_VAR:
      return a->nat == b->nat;
    case VAL_LAM:
    case VAL_PLAM:
      return 0;
    case VAL_PI:
    case VAL_SIGMA:
      return conv_binder(m, level, a, b);
    case VAL_PATHP:
      return conv_pathp(m, level, a, b);
    case VAL_IVAL:
      return ival_equal(a, b);
    case VAL_PAPP:
    case VAL_APP:
      if (!conv_values(m, level, a->dom, b->dom))
        return 0;
      a = a->arg;
      b = b->arg;
      break;
    case VAL_OP:
    case VAL_STUCK:
      if (val_is(a, OP_SYSTEM) && val_is(b, OP_SYSTEM)) {
        int exact = conv_system_exact(m, level, a, b);
        if (exact != 0)
          return exact > 0;
        return conv_system(m, level, a, b) && conv_system(m, level, b, a);
      }
      if (!same_head(a, b))
        return 0;
      if (a->argc == 0)
        return 1;
      for (i = 0; i + 1u < a->argc; i++)
        if (!conv_values(m, level, a->args[i], b->args[i]))
          return 0;
      a = a->args[a->argc - 1u];
      b = b->args[b->argc - 1u];
      break;
    }
  }
  return 0;
}

int conv_values(Machine *m, uint32_t level, const Value *a, const Value *b) {
  int same;
  if (a == NULL || b == NULL || !enter(m))
    return 0;
  same = conv_loop(m, level, a, b);
  m->depth--;
  return same;
}

static Core *new_core(Machine *m, CoreKind kind) {
  Core *c = arena_alloc(m->arena, sizeof *c);
  if (c == NULL) {
    oom(m);
    return NULL;
  }
  c->kind = kind;
  return c;
}

static const Core *core_leaf(Machine *m, CoreKind kind, uint64_t nat) {
  Core *c = new_core(m, kind);
  if (c != NULL)
    c->nat = nat;
  return c;
}

static const Core *quote_var(Machine *m, uint32_t level, const Value *v) {
  Core *c;
  if (v->nat >= level) {
    internal(m, "a variable above its level");
    return NULL;
  }
  c = new_core(m, CORE_VAR);
  if (c != NULL)
    c->index = level - 1u - (uint32_t)v->nat;
  return c;
}

static const Core *quote_app(Machine *m, uint32_t level, const Value *v) {
  const Core *fn = quote_value(m, level, v->dom);
  const Core *arg = quote_value(m, level, v->arg);
  Core *c;
  if (fn == NULL || arg == NULL)
    return NULL;
  c = new_core(m, CORE_APP);
  if (c == NULL)
    return NULL;
  c->a = fn;
  c->b = arg;
  return c;
}

static const Core *core_pair(Machine *m, CoreKind kind, const Core *a, const Core *b) {
  Core *c;
  if (a == NULL || (b == NULL && kind != CORE_INEG))
    return NULL;
  c = new_core(m, kind);
  if (c == NULL)
    return NULL;
  c->a = a;
  c->b = b;
  return c;
}

/* The two ends of a PATHP or a PAPP value. */
static const Core *const *quote_ends(Machine *m, uint32_t level, const Value *v) {
  const Core **ends = arena_alloc(m->arena, 2u * sizeof *ends);
  const Value *e0;
  const Value *e1;
  if (ends == NULL) {
    oom(m);
    return NULL;
  }
  if (v->kind == VAL_PATHP) {
    e0 = pathp_end(m, v, 0);
    e1 = pathp_end(m, v, 1);
    if (e0 == NULL || e1 == NULL)
      return NULL;
  } else {
    if (v->argc != 2 || v->args[0] == NULL || v->args[1] == NULL) {
      internal(m, "a path with no ends");
      return NULL;
    }
    e0 = v->args[0];
    e1 = v->args[1];
  }
  ends[0] = quote_value(m, level, e0);
  ends[1] = quote_value(m, level, e1);
  return ends[0] != NULL && ends[1] != NULL ? ends : NULL;
}

static const Core *quote_binder(Machine *m, uint32_t level, const Value *v, CoreKind kind) {
  int has_dom = kind == CORE_PI || kind == CORE_SIGMA;
  int interval = kind == CORE_PLAM || kind == CORE_PATHP;
  const Core *dom = has_dom ? quote_value(m, level, v->dom) : NULL;
  const Core *body = quote_value(m, level + 1u, closure_apply(m, v, interval ? val_ivar(m, level) : val_var(m, level)));
  const Core *const *ends = kind == CORE_PATHP ? quote_ends(m, level, v) : NULL;
  Core *c;
  if (body == NULL || (dom == NULL && has_dom) || (ends == NULL && kind == CORE_PATHP))
    return NULL;
  c = new_core(m, kind);
  if (c == NULL)
    return NULL;
  c->name = v->name;
  c->a = dom;
  c->b = body;
  c->args = ends;
  c->argc = ends != NULL ? 2u : 0u;
  return c;
}

static const Core *quote_lit(Machine *m, uint32_t level, uint32_t lit) {
  Core *c;
  if ((lit >> 1u) >= level) {
    internal(m, "an interval variable above its level");
    return NULL;
  }
  c = new_core(m, CORE_VAR);
  if (c == NULL)
    return NULL;
  c->index = level - 1u - (lit >> 1u);
  return (lit & 1u) != 0u ? core_pair(m, CORE_INEG, c, NULL) : c;
}

static const Core *quote_ival(Machine *m, uint32_t level, const Value *v) {
  const Core *out = core_leaf(m, CORE_IZERO, 0);
  const Core *t;
  const IConj *k;
  uint32_t i;
  uint32_t j;
  for (i = 0; i < v->conj_count; i++) {
    k = &v->conj[i];
    t = k->count == 0 ? core_leaf(m, CORE_IONE, 0) : quote_lit(m, level, k->lits[0]);
    for (j = 1; j < k->count; j++)
      t = core_pair(m, CORE_IMEET, t, quote_lit(m, level, k->lits[j]));
    out = i == 0 ? t : core_pair(m, CORE_IJOIN, out, t);
  }
  return out;
}

static const Core *quote_papp(Machine *m, uint32_t level, const Value *v) {
  const Core *path = quote_value(m, level, v->dom);
  const Core *r = quote_value(m, level, v->arg);
  const Core *const *ends = quote_ends(m, level, v);
  Core *c;
  if (path == NULL || r == NULL || ends == NULL)
    return NULL;
  c = new_core(m, CORE_PAPP);
  if (c == NULL)
    return NULL;
  c->a = path;
  c->b = r;
  c->args = ends;
  c->argc = 2;
  return c;
}

static const Core *quote_op(Machine *m, uint32_t level, const Value *v) {
  const Core **args = arena_alloc(m->arena, ((size_t)v->argc + 1u) * sizeof *args);
  Core *c;
  uint32_t i;
  if (args == NULL) {
    oom(m);
    return NULL;
  }
  if (v->op == OP_SYSTEM) {
    for (i = 0; i + 1u < v->argc; i += 2u) {
      const Value *key = face_norm(m, v->args[i]);
      const Value *br = key != NULL && key->conj_count == 1u ? val_face(m, v->args[i + 1u], &key->conj[0]) : v->args[i + 1u];
      args[i] = quote_value(m, level, key);
      args[i + 1u] = quote_value(m, level, br);
      if (args[i] == NULL || args[i + 1u] == NULL)
        return NULL;
    }
  } else {
    for (i = 0; i < v->argc; i++) {
      args[i] = quote_value(m, level, v->args[i]);
      if (args[i] == NULL)
        return NULL;
    }
  }
  c = new_core(m, CORE_OP);
  if (c == NULL)
    return NULL;
  c->op = v->op;
  c->inst = v->inst;
  c->field = v->field;
  c->args = args;
  c->argc = v->argc;
  return c;
}

static const Core *quote_inner(Machine *m, uint32_t level, const Value *v) {
  switch (v->kind) {
  case VAL_TEXT: {
    Core *c = new_core(m, CORE_TEXT);
    if (c) c->text = v->text;
    return c;
  }
  case VAL_NAT:
    return core_leaf(m, CORE_NAT, v->nat);
  case VAL_UNIV:
    return core_leaf(m, CORE_UNIV, v->nat);
  case VAL_VAR:
    return quote_var(m, level, v);
  case VAL_APP:
    return quote_app(m, level, v);
  case VAL_LAM:
    return quote_binder(m, level, v, CORE_LAM);
  case VAL_PI:
    return quote_binder(m, level, v, CORE_PI);
  case VAL_SIGMA:
    return quote_binder(m, level, v, CORE_SIGMA);
  case VAL_OP:
  case VAL_STUCK:
    return quote_op(m, level, v);
  case VAL_PLAM:
    return quote_binder(m, level, v, CORE_PLAM);
  case VAL_PATHP:
    return quote_binder(m, level, v, CORE_PATHP);
  case VAL_IVAL:
    return quote_ival(m, level, v);
  case VAL_PAPP:
    return quote_papp(m, level, v);
  }
  internal(m, "an unknown value");
  return NULL;
}

const Core *quote_value(Machine *m, uint32_t level, const Value *v) {
  const Core *c;
  if (v == NULL || !enter(m))
    return NULL;
  c = quote_inner(m, level, v);
  m->depth--;
  return c;
}

const char *op_name(const Machine *m, Op op, uint32_t inst, uint32_t field) {
  if (op == OP_FAMILY)
    return inst < m->family_count && m->families[inst].name != NULL ? m->families[inst].name : "?";
  if (op == OP_CTOR)
    return inst < m->ctor_count && m->ctors[inst].name != NULL ? m->ctors[inst].name : "?";
  if (op == OP_PROJ)
    return inst < m->ctor_count && field < m->ctors[inst].field_count &&
           m->ctors[inst].fields != NULL && m->ctors[inst].fields[field].name != NULL
           ? m->ctors[inst].fields[field].name : "?";
  return (size_t)op < sizeof OP_NAMES / sizeof OP_NAMES[0] && OP_NAMES[op] != NULL ? OP_NAMES[op] : "?";
}

/* The printer keeps len + 4 <= cap, so "..." always fits. */
typedef struct {
  Machine *m;
  char *buf;
  size_t cap;
  size_t len;
  int full;
  int unprintable;
  int output;
  const char *const *names;
  uint32_t name_count;
  const char *extra[PRINT_NAMES_MAX];
  uint32_t extra_count;
  unsigned depth;
} Printer;

static void put(Printer *p, const char *s) {
  size_t n = strlen(s);
  if (p->full)
    return;
  if (p->len + n + 4u <= p->cap) {
    memcpy(p->buf + p->len, s, n + 1u);
    p->len += n;
    return;
  }
  memcpy(p->buf + p->len, "...", 4u);
  p->len += 3u;
  p->full = 1;
}

static void print_text(Printer *p, TextSpan text) {
  put(p, "\"");
  for (size_t i = 0; i < text.len && !p->full;) {
    unsigned char ch = (unsigned char)text.data[i];
    char buf[7];
    if (ch == '"') put(p, "\\\"");
    else if (ch == '\\') put(p, "\\\\");
    else if (ch == '\n') put(p, "\\n");
    else if (ch == '\r') put(p, "\\r");
    else if (ch == '\t') put(p, "\\t");
    else if (ch < 32 || ch == 127) {
      snprintf(buf, sizeof buf, "\\u%04x", (unsigned)ch);
      put(p, buf);
    } else {
      /* A printer limit must not split a scalar in a diagnostic. */
      size_t n = 1;
      while (n < 4 && i + n < text.len && ((unsigned char)text.data[i + n] & 0xc0u) == 0x80u) ++n;
      memcpy(buf, text.data + i, n);
      buf[n] = 0;
      put(p, buf);
      i += n;
      continue;
    }
    ++i;
  }
  put(p, "\"");
}

static void print_op_name(Printer *p, const Value *v) {
  const char *name = op_name(p->m, v->op, v->inst, v->field);
  /* Generated cofamily names have no spelling in the surface lexer. */
  if (strchr(name, '.') != NULL || strcmp(name, "?") == 0) {
    put(p, "?");
    p->unprintable = 1;
    p->full = 1;
    return;
  }
  put(p, name);
}

static const char *var_name(Printer *p, uint64_t level) {
  if (level < p->name_count && p->names != NULL && p->names[level] != NULL)
    return p->names[level];
  if (level >= p->name_count && level - p->name_count < p->extra_count && level - p->name_count < PRINT_NAMES_MAX)
    return p->extra[level - p->name_count];
  put(p, "_");
  p->unprintable = 1;
  p->full = 1;
  return "";
}

static void print_value(Printer *p, const Value *v, int atom);

static int is_glue(const Value *v) {
  return v != NULL && (v->kind == VAL_OP || v->kind == VAL_STUCK) && (v->op == OP_GLUE || v->op == OP_GLUE_ELEM || v->op == OP_UNGLUE);
}

static int is_chain(const Value *v) {
  return v != NULL && (v->kind == VAL_OP || v->kind == VAL_STUCK) && v->argc > 0 && v->op != OP_SYSTEM && v->op != OP_FIN_CASE && v->op != OP_TASK_CELL && !is_glue(v);
}

static int print_name_taken(const Printer *p, const char *name) {
  if (strcmp(name, "PathP") == 0 || strcmp(name, "i0") == 0 || strcmp(name, "i1") == 0)
    return 1; /* printed path types and interval ends are outside OP_NAMES */
  for (uint32_t i = 0; i < p->name_count; i++)
    if (p->names[i] != NULL && strcmp(p->names[i], name) == 0)
      return 1;
  for (uint32_t i = 0; i < p->extra_count && i < PRINT_NAMES_MAX; i++)
    if (strcmp(p->extra[i], name) == 0)
      return 1;
  for (size_t i = 0; i < sizeof OP_NAMES / sizeof OP_NAMES[0]; i++)
    if (strcmp(OP_NAMES[i], name) == 0)
      return 1;
  for (uint32_t i = 0; i < p->m->family_count; i++)
    if (strcmp(p->m->families[i].name, name) == 0)
      return 1;
  for (uint32_t i = 0; i < p->m->ctor_count; i++) {
    const CtorInfo *ctor = &p->m->ctors[i];
    if (ctor->name != NULL && strcmp(ctor->name, name) == 0)
      return 1;
    for (uint32_t j = 0; j < ctor->field_count; j++)
      if (strcmp(ctor->fields[j].name, name) == 0)
        return 1;
  }
  return 0;
}

static void print_binder(Printer *p, const Value *v) {
  uint32_t level = p->name_count + p->extra_count;
  const char *name = v->name != NULL ? v->name : "x";
  char fresh[32];
  uint32_t suffix = 0;
  /* A cocell elaborates D A to D.pos -> A. Print its live public name. */
  if (v->kind == VAL_PI && v->name == NULL && v->dom != NULL && val_is(v->dom, OP_FAMILY) &&
      v->dom->inst < p->m->family_count && p->m->families[v->dom->inst].is_cocell_pos &&
      p->m->families[v->dom->inst].cocell_name != NULL) {
    const Value *body = closure_apply(p->m, v, val_var(p->m, level));
    put(p, p->m->families[v->dom->inst].cocell_name);
    put(p, " ");
    print_value(p, body, 1);
    return;
  }
  /* These generated closures can depend on hidden position types. */
  if (name[0] == '.') {
    put(p, "?");
    p->unprintable = 1;
    p->full = 1;
    return;
  }
  while (print_name_taken(p, name) || name[0] == '%') {
    snprintf(fresh, sizeof fresh, "x%u", ++suffix);
    name = fresh;
  }
  int interval = v->kind == VAL_PLAM || v->kind == VAL_PATHP;
  const Value *body = closure_apply(p->m, v, interval ? val_ivar(p->m, level) : val_var(p->m, level));
  int binder_dom = v->dom != NULL && (v->dom->kind == VAL_PI || v->dom->kind == VAL_SIGMA || v->dom->kind == VAL_LAM || v->dom->kind == VAL_UNIV);
  switch (v->kind) {
  case VAL_LAM:
  case VAL_PLAM:
    put(p, "fun ");
    put(p, name);
    put(p, " => ");
    break;
  case VAL_PATHP:
    put(p, "PathP (fun ");
    put(p, name);
    put(p, " => ");
    break;
  case VAL_PI:
    if (v->name == NULL) {
      print_value(p, v->dom, binder_dom);
      put(p, " -> ");
      break;
    }
    put(p, "(");
    put(p, name);
    put(p, " : ");
    print_value(p, v->dom, 0);
    put(p, ") -> ");
    break;
  case VAL_SIGMA:
    put(p, "Sigma (");
    put(p, name);
    put(p, " : ");
    print_value(p, v->dom, 0);
    put(p, ") ");
    break;
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_UNIV:
  case VAL_OP:
  case VAL_VAR:
  case VAL_APP:
  case VAL_STUCK:
  case VAL_IVAL:
  case VAL_PAPP:
    break;
  }
  if (p->extra_count < PRINT_NAMES_MAX)
    p->extra[p->extra_count] = name;
  p->extra_count++;
  print_value(p, body, v->kind == VAL_SIGMA);
  p->extra_count--;
  if (v->kind == VAL_PATHP) {
    put(p, ") ");
    print_value(p, pathp_end(p->m, v, 0), 1);
    put(p, " ");
    print_value(p, pathp_end(p->m, v, 1), 1);
  }
}

/* A join of meets: a meet binds closer than a join, so only an atom
   position needs parentheses. */
static void print_ival(Printer *p, const Value *v, int atom) {
  int parens = atom && (v->conj_count > 1u || (v->conj_count == 1u && v->conj[0].count > 1u));
  uint32_t i;
  uint32_t j;
  uint32_t lit;
  put(p, v->conj_count == 0 ? "i0" : "");
  put(p, parens ? "(" : "");
  for (i = 0; i < v->conj_count; i++) {
    put(p, i == 0 ? "" : " \\/ ");
    put(p, v->conj[i].count == 0 ? "i1" : "");
    for (j = 0; j < v->conj[i].count; j++) {
      lit = v->conj[i].lits[j];
      put(p, j == 0 ? "" : " /\\ ");
      put(p, (lit & 1u) != 0 ? "~" : "");
      put(p, var_name(p, lit >> 1u));
    }
  }
  put(p, parens ? ")" : "");
}

/* A system prints as its tube, `fun i => [ k -> t, ... ]`: each branch is
   applied to ONE fresh interval name, so all bodies share that binder. A
   key is in the outer context. A GLUE tube prints `fun (_ : I) => [ ... ]`:
   the Glue rules refuse other binders, and a Glue branch does not use it. */
static void print_system(Printer *p, const Value *v, int atom, int glue) {
  uint32_t level = p->name_count + p->extra_count;
  const Value *first = v->argc >= 2u ? v->args[1] : NULL;
  const char *name = first != NULL && first->kind == VAL_PLAM && first->name != NULL ? first->name : "i";
  char fresh[32];
  uint32_t suffix = 0;
  uint32_t k;
  name = glue ? "_" : name;
  while (!glue && (print_name_taken(p, name) || name[0] == '%')) {
    snprintf(fresh, sizeof fresh, "_x%u", suffix++);
    name = fresh;
  }
  put(p, atom ? "(" : "");
  put(p, "fun ");
  put(p, glue ? "(_ : I)" : name);
  put(p, " => [");
  if (p->extra_count < PRINT_NAMES_MAX)
    p->extra[p->extra_count] = name;
  p->extra_count++;
  for (k = 0; k + 1u < v->argc; k += 2u) {
    const Value *key = face_norm(p->m, v->args[k]);
    const Value *br = key != NULL && key->conj_count == 1u ? val_face(p->m, v->args[k + 1u], &key->conj[0]) : v->args[k + 1u];
    put(p, k == 0 ? " " : ", ");
    print_value(p, v->args[k], 0);
    put(p, " -> ");
    print_value(p, line_at(p->m, br, val_ivar(p->m, level)), 0);
  }
  p->extra_count--;
  put(p, " ]");
  put(p, atom ? ")" : "");
}

/* Glue A phi sys, glue sys a and unglue g. glue does not print phi, and
   unglue does not print A, phi and sys: the checker reads them from the
   type. */
static void print_glue(Printer *p, const Value *v, int atom) {
  uint32_t first = v->op == OP_UNGLUE ? 3u : v->op == OP_GLUE_ELEM ? 1u : 0u;
  uint32_t i;
  put(p, atom ? "(" : "");
  print_op_name(p, v);
  for (i = first; i < v->argc; i++) {
    put(p, " ");
    if (val_is(v->args[i], OP_SYSTEM))
      print_system(p, v->args[i], 1, 1);
    else
      print_value(p, v->args[i], 1);
  }
  put(p, atom ? ")" : "");
}

static void print_other(Printer *p, const Value *v, int atom) {
  char num[96];
  if (v == NULL) {
    put(p, "?");
    return;
  }
  /* Internal finite cases have no surface form. Do not report printable
     source syntax when replay would resolve an unknown or unrelated name. */
  if ((v->kind == VAL_OP || v->kind == VAL_STUCK) && v->op == OP_FIN_CASE) {
    put(p, "?");
    p->unprintable = 1;
    p->full = 1;
    return;
  }
  if ((v->kind == VAL_OP || v->kind == VAL_STUCK) && v->op == OP_TASK_CELL) {
    if (p->output) {
      diag_fail(p->m->diag, "TASK_COHERENCE", p->m->def, "use mock to observe a Task result");
      p->full = 1;
      return;
    }
    put(p, "?");
    p->unprintable = 1;
    p->full = 1;
    return;
  }
  if (v->kind == VAL_OP && v->op == OP_SYSTEM) {
    print_system(p, v, atom, 0);
    return;
  }
  if (is_glue(v)) {
    print_glue(p, v, atom);
    return;
  }
  switch (v->kind) {
  case VAL_TEXT:
    print_text(p, v->text);
    return;
  case VAL_NAT:
    snprintf(num, sizeof num, "%llu", (unsigned long long)v->nat);
    put(p, num);
    return;
  case VAL_VAR:
    put(p, var_name(p, v->nat));
    return;
  case VAL_OP:
  case VAL_STUCK:
    print_op_name(p, v);
    return;
  case VAL_IVAL:
    print_ival(p, v, atom);
    return;
  case VAL_UNIV:
  case VAL_APP:
  case VAL_LAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_PLAM:
  case VAL_PATHP:
  case VAL_PAPP:
    break;
  }
  if (atom)
    put(p, "(");
  switch (v->kind) {
  case VAL_UNIV:
    snprintf(num, sizeof num, "Type %llu", (unsigned long long)v->nat);
    put(p, num);
    break;
  case VAL_APP:
    print_value(p, v->dom, v->dom->kind != VAL_APP && v->dom->kind != VAL_VAR);
    put(p, " ");
    print_value(p, v->arg, 1);
    break;
  case VAL_LAM:
  case VAL_PI:
  case VAL_SIGMA:
  case VAL_PLAM:
  case VAL_PATHP:
    print_binder(p, v);
    break;
  case VAL_PAPP:
    print_value(p, v->dom, v->dom->kind != VAL_PAPP && v->dom->kind != VAL_APP && v->dom->kind != VAL_VAR);
    put(p, " @ ");
    print_value(p, v->arg, 1);
    break;
  case VAL_TEXT:
  case VAL_NAT:
  case VAL_VAR:
  case VAL_OP:
  case VAL_STUCK:
  case VAL_IVAL:
    break;
  }
  if (atom)
    put(p, ")");
}

static void print_value(Printer *p, const Value *v, int atom) {
  uint32_t open = 0;
  uint32_t i;
  if (p->depth >= PRINT_DEPTH_MAX) {
    put(p, "...");
    p->full = 1;
    return;
  }
  p->depth++;
  while (is_chain(v) && !p->full) {
    /* The seed type precedes dialog's transition. The summary type
       follows watchDialog's terminal handler. Both are inferred. */
    uint32_t last = v->argc - 1u - (v->op == OP_WATCH_DIALOG);
    uint32_t count = last;
    /* Diagnostics may describe the syntax. An output observation,
       including one nested inside a pair or path, cannot expose it. */
    if (p->output && v->op == OP_DIALOG_INTRO) {
      diag_fail(p->m->diag, "TASK_COHERENCE", p->m->def, "use step to observe a Dialog");
      p->full = 1;
      break;
    }
    if (p->output && ((v->op >= OP_DONE && v->op <= OP_TASK_CELL) ||
                      v->op == OP_CONVERSE || v->op == OP_WATCH_DIALOG)) {
      diag_fail(p->m->diag, "TASK_COHERENCE", p->m->def, "use mock to observe a Task result");
      p->full = 1;
      break;
    }
    if (v->op == OP_DONE) count = 0; /* its type argument is implicit */
    if (atom) {
      put(p, "(");
      open++;
    }
    print_op_name(p, v);
    /* A family fold omits RES. A block fold prints its targets first. */
    if (v->op == OP_FOLD_FAMILY) {
      const FamilyInfo *f = &p->m->families[v->inst];
      if (count > 0u) count--;
      if (f->block_count > 1u && count >= f->block_count) {
        count -= f->block_count;
        for (i = 0; i < f->block_count; i++) {
          put(p, " ");
          print_value(p, v->args[count + i], 1);
        }
      }
    }
    /* The value type of mapGet and mapSet is inferred by the surface form. */
    for (i = v->op == OP_DIALOG_INTRO; i < count; i++) {
      put(p, " ");
      print_value(p, v->args[i], 1);
    }
    put(p, " ");
    v = v->args[last];
    atom = 1;
  }
    print_other(p, v, atom);
  for (i = 0; i < open; i++)
    put(p, ")");
  p->depth--;
}

static int format_value(Machine *m, const char *const *names, uint32_t name_count, const Value *v,
                        char *buf, size_t cap, int *unprintable, int output) {
  Printer p;
  if (unprintable != NULL)
    *unprintable = 0;
  if (cap == 0)
    return 0;
  buf[0] = '\0';
  if (cap < 4u)
    return 0;
  memset(&p, 0, sizeof p);
  p.m = m;
  p.buf = buf;
  p.cap = cap;
  p.names = names;
  p.name_count = name_count;
  p.output = output;
  print_value(&p, v, 0);
  if (unprintable != NULL)
    *unprintable = p.unprintable;
  return !p.full && !m->diag->set;
}

int value_print_output(Machine *m, const Value *v, char *buf, size_t cap) {
  return format_value(m, NULL, 0, v, buf, cap, NULL, 1);
}

int value_print_kind(Machine *m, const char *const *names, uint32_t name_count, const Value *v, char *buf, size_t cap, int *unprintable) {
  return format_value(m, names, name_count, v, buf, cap, unprintable, 0);
}

int value_print(Machine *m, const char *const *names, uint32_t name_count, const Value *v, char *buf, size_t cap) {
  return value_print_kind(m, names, name_count, v, buf, cap, NULL);
}
