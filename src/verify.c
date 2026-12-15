/* A proof over the actual first-order program. Straight-line code uses
   intervals and sets of immutable blocks. For loops we exhaust the bounded
   input product and follow the counter, including each individual store.
   Unsupported joins, unknown bounds and exhausted analysis all refuse. */
#include "ir.h"

#include <string.h>
#include "front/base.h"

typedef struct Word Word;
typedef struct Block Block;
typedef struct Fact Fact;

/* A reference is a nonempty list of possible allocations. A scalar is
   an inclusive interval, optionally a token for two specific operands. */
struct Block {
  const Word *const *fields;
  size_t size;
  const Block *next;
};

struct Word {
  uint64_t lo, hi;
  const Block *refs;
  IrOp op;
  const Word *a, *b;
};

struct Fact {
  IrOp op;
  const Word *a, *b;
  const Fact *next;
};

typedef struct {
  Arena arena;
  const IrFunc *fn;
  IrBudget *max;
  const char *error;
  unsigned shape, steps, loops;
  unsigned char counter[IR_MAX_LOCALS];
} Check;

typedef struct {
  const Word **locals;
  const Fact *facts;
  unsigned words;
} State;

static int refuse(Check *c, const char *code) {
  if (!c->error) c->error = code;
  return 0;
}

static void *reserve(Check *c, size_t n) {
  void *p = arena_alloc(&c->arena, n);
  if (!p) refuse(c, "REFUSE_BUDGET");
  return p;
}

/* Structural checks cover dead branches too. Reserve slots for operands,
   the writer's arithmetic scratch work, and enclosing control frames. */
static int stack(Check *c, unsigned n) {
  if (n > IR_MAX_STACK) return refuse(c, "REFUSE_STACK");
  if (n > c->max->stack) c->max->stack = n;
  if (++c->shape > IR_MAX_STEPS) return refuse(c, "REFUSE_BUDGET");
  return 1;
}

static int local(Check *c, uint32_t k) {
  return (k < c->fn->local_count && !c->counter[k]) || refuse(c, "REFUSE_LOCAL");
}

static int expression(Check *c, const IrExpr *e, unsigned d) {
  if (!e) return refuse(c, "REFUSE_IR");
  if (!stack(c, d + 1u)) return 0;
  switch (e->kind) {
  case IR_EXPR_CONST: return 1;
  case IR_EXPR_LOCAL: return local(c, e->local);
  case IR_EXPR_BINARY:
  case IR_EXPR_PROOF:
    if ((unsigned)e->op > IR_OP_OR) return refuse(c, "REFUSE_IR");
    /* mulCarry holds b, MAX, 1, a and a before testing for zero. */
    return stack(c, d + 5u) && expression(c, e->left, d + 1u) &&
           expression(c, e->right, d + 1u) &&
           (!e->proof || expression(c, e->proof, d + 1u));
  case IR_EXPR_LOAD:
    if (e->field >= IR_WORDS) return refuse(c, "REFUSE_BOUNDS");
    return expression(c, e->left, d + 1u);
  }
  return refuse(c, "REFUSE_IR");
}

static int structure(Check *c, const IrBlock *block, unsigned d, int root) {
  if (!stack(c, d + 4u)) return 0;
  if ((root && !block->count) || (block->count && !block->items)) return refuse(c, "REFUSE_IR");
  for (size_t i = 0; i < block->count; i++) {
    const IrStmt *s = block->items[i];
    if (!s || (unsigned)s->kind > IR_STMT_RETURN) return refuse(c, "REFUSE_IR");
    if (s->kind == IR_STMT_TRAP) return refuse(c, "REFUSE_TRAP");
    if ((s->kind == IR_STMT_RETURN) != (root && i + 1u == block->count))
      return refuse(c, "REFUSE_IR");
    if (s->kind != IR_STMT_ALLOC && s->kind != IR_STMT_SWITCH &&
        !expression(c, s->expr, d + (s->kind == IR_STMT_RETURN && s->present))) return 0;
    switch (s->kind) {
    case IR_STMT_SET:
      if (!local(c, s->local)) return 0;
      break;
    case IR_STMT_ALLOC:
      if (!local(c, s->local)) return 0;
      if (!s->fields || !s->field_count || s->field_count > IR_WORDS) return refuse(c, "REFUSE_HEAP");
      for (size_t k = 0; k < s->field_count; k++)
        if (!expression(c, s->fields[k], d + 1u)) return 0;
      break;
    case IR_STMT_IF:
      if (!structure(c, &s->body, d + 1u, 0) || !structure(c, &s->otherwise, d + 1u, 0)) return 0;
      break;
    case IR_STMT_SWITCH:
      if (!s->arms || !s->arm_count || s->arm_count > IR_MAX_CASES) return refuse(c, "REFUSE_INDEX");
      if (!expression(c, s->expr, d + 1u + (unsigned)s->arm_count)) return 0;
      for (size_t k = 0; k < s->arm_count; k++)
        if (!structure(c, &s->arms[k], d + 1u + (unsigned)s->arm_count, 0)) return 0;
      break;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      if (s->walk && s->kind != IR_STMT_WHILE) return refuse(c, "REFUSE_IR");
      if (!local(c, s->counter)) return 0;
      c->loops = 1;
      c->counter[s->counter] = 1;
      if (s->kind == IR_STMT_WHILE && !local(c, s->local)) return 0;
      if (!structure(c, &s->body, d + 2u, 0)) return 0;
      c->counter[s->counter] = 0;
      break;
    case IR_STMT_TRAP:
      return refuse(c, "REFUSE_TRAP");
    case IR_STMT_RETURN:
      if ((s->present != NULL) != c->fn->optional) return refuse(c, "REFUSE_IR");
      if (s->present && !expression(c, s->present, d)) return 0;
      if (s->demand && !expression(c, s->demand, d)) return 0;
      break;
    }
  }
  return 1;
}

static Word *range(Check *c, uint64_t lo, uint64_t hi) {
  Word *v = reserve(c, sizeof *v);
  if (v) {
    v->lo = lo;
    v->hi = hi;
  }
  return v;
}

/* A local assignment keeps the identity of its value. Matching intervals
   alone would let a witness for x + y justify a different sum. */
static int same(const Word *a, const Word *b) {
  return a == b || (a && b && !a->refs && !b->refs && !a->a && !b->a &&
                   a->lo == a->hi && b->lo == b->hi && a->lo == b->lo);
}

static const Word *join(Check *c, const Word *a, const Word *b) {
  Word *out;
  if (!a || !b) return NULL;
  if (same(a, b)) return a;
  if (!!a->refs != !!b->refs) return NULL;
  out = range(c, a->lo < b->lo ? a->lo : b->lo, a->hi > b->hi ? a->hi : b->hi);
  if (!out) return NULL;
  if (a->a && a->op == b->op && same(a->a, b->a) && same(a->b, b->b)) {
    out->op = a->op;
    out->a = a->a;
    out->b = a->b;
  }
  out->refs = a->refs;
  for (const Block *p = b->refs; p; p = p->next) {
    Block *q = reserve(c, sizeof *q);
    if (!q) return NULL;
    *q = *p;
    q->next = out->refs;
    out->refs = q;
  }
  return out;
}

static const Word *fail_word(Check *c, const char *code) {
  refuse(c, code);
  return NULL;
}

static const Word *get_field(Check *c, const Word *v, uint32_t k) {
  const Word *out = NULL;
  if (!v || !v->refs) return fail_word(c, "REFUSE_BOUNDS");
  for (const Block *p = v->refs; p; p = p->next) {
    if (k >= p->size) return fail_word(c, "REFUSE_BOUNDS");
    out = out ? join(c, out, p->fields[k]) : p->fields[k];
    if (!out) return fail_word(c, "REFUSE_BOUNDS");
  }
  return out;
}

static int exceeds(IrOp op, uint64_t x, uint64_t y) {
  return op == IR_OP_ADD_CARRY ? x > UINT64_MAX - y : y != 0 && x > UINT64_MAX / y;
}

static const Word *proof(Check *c, State *s, IrOp op, const Word *a, const Word *b) {
  const Fact *fact = s->facts;
  Word *v;
  while (fact && !(fact->op == op && same(fact->a, a) && same(fact->b, b))) fact = fact->next;
  if (!fact) return fail_word(c, "REFUSE_EVIDENCE");
  if (op == IR_OP_EQ && b->hi == 0 && a->hi)
    return range(c, a->lo ? a->lo : 1, a->hi);
  if (op != IR_OP_ADD_CARRY && op != IR_OP_MUL_CARRY)
    return fail_word(c, "REFUSE_EVIDENCE");
  v = range(c, 0, 0);
  if (v) {
    v->op = op;
    v->a = a;
    v->b = b;
  }
  return v;
}

static uint64_t sub(uint64_t x, uint64_t y) { return x > y ? x - y : 0; }

static const Word *value(Check *c, State *s, const IrExpr *e) {
  const Word *a, *b, *w;
  IrOp carry;
  if (c->error) return NULL;
  switch (e->kind) {
  case IR_EXPR_CONST: return range(c, e->value, e->value);
  case IR_EXPR_LOCAL:
    return s->locals[e->local] ? s->locals[e->local] : fail_word(c, "REFUSE_LOCAL");
  case IR_EXPR_LOAD: return get_field(c, value(c, s, e->left), e->field);
  case IR_EXPR_BINARY:
  case IR_EXPR_PROOF:
    break;
  }
  a = value(c, s, e->left);
  b = value(c, s, e->right);
  if (!a || !b || a->refs || b->refs) return fail_word(c, "REFUSE_IR");
  if (e->kind == IR_EXPR_PROOF) return proof(c, s, e->op, a, b);
  switch (e->op) {
  case IR_OP_ADD:
  case IR_OP_MUL:
    carry = e->op == IR_OP_ADD ? IR_OP_ADD_CARRY : IR_OP_MUL_CARRY;
    w = e->proof ? value(c, s, e->proof) : NULL;
    if (exceeds(carry, a->hi, b->hi)) {
      if (!w || !w->a || w->op != carry || !same(w->a, a) || !same(w->b, b))
        return fail_word(c, "REFUSE_OVERFLOW");
      return range(c, 0, UINT64_MAX);
    }
    return e->op == IR_OP_ADD ? range(c, a->lo + b->lo, a->hi + b->hi) :
                                range(c, a->lo * b->lo, a->hi * b->hi);
  case IR_OP_ADD_CARRY:
  case IR_OP_MUL_CARRY:
    return range(c, exceeds(e->op, a->lo, b->lo), exceeds(e->op, a->hi, b->hi));
  case IR_OP_DIV:
  case IR_OP_MOD:
    if (b->lo == 0) return fail_word(c, "REFUSE_DIVISOR");
    if (e->op == IR_OP_DIV) return range(c, a->lo / b->hi, a->hi / b->lo);
    if (a->lo == a->hi && b->lo == b->hi)
      return range(c, a->lo % b->lo, a->lo % b->lo);
    return range(c, 0, b->hi - 1u);
  case IR_OP_SUB:
    return range(c, sub(a->lo, b->hi), sub(a->hi, b->lo));
  case IR_OP_EQ:
    return range(c, same(a, b), a->lo <= b->hi && b->lo <= a->hi);
  case IR_OP_LE:
    return range(c, a->hi <= b->lo, a->lo <= b->hi);
  case IR_OP_OR:
    if (a->hi > 1 || b->hi > 1) return fail_word(c, "REFUSE_FLAG");
    return range(c, a->lo | b->lo, a->hi | b->hi);
  }
  return fail_word(c, "REFUSE_IR");
}

static int execute(Check *c, State *s, const IrBlock *block);

/* A tag test narrows only the pointer that was actually tested. This is
   what licenses a load in some but rules it out in none. */
static int select_tag(Check *c, State *s, const IrExpr *test, uint64_t tag) {
  if (test->kind == IR_EXPR_LOAD && test->field == 0 && test->left->kind == IR_EXPR_LOCAL) {
    uint32_t k = test->left->local;
    const Word *addr = s->locals[k];
    Word *v = range(c, 0, 0);
    if (!v || !addr || !addr->refs) return refuse(c, "REFUSE_BOUNDS");
    for (const Block *p = addr->refs; p; p = p->next) {
      if (p->fields[0]->lo == tag) {
        Block *q = reserve(c, sizeof *q);
        if (!q) return 0;
        *q = *p;
        q->next = v->refs;
        v->refs = q;
      }
    }
    if (!v->refs) return 0;
    s->locals[k] = v;
  }
  return 1;
}

static int arm(Check *c, State *s, const IrStmt *stmt, uint64_t key) {
  const IrExpr *e = stmt->expr;
  Fact guard;
  int ok;
  if (stmt->kind == IR_STMT_SWITCH) return execute(c, s, stmt->arms + key);
  if (key) return execute(c, s, &stmt->body);
  if (e->kind != IR_EXPR_BINARY) return execute(c, s, &stmt->otherwise);
  guard.next = s->facts;
  guard.op = e->op;
  guard.a = value(c, s, e->left);
  guard.b = value(c, s, e->right);
  if (!guard.a || !guard.b) return 0;
  s->facts = &guard;
  ok = execute(c, s, &stmt->otherwise);
  s->facts = guard.next;
  return ok;
}

static int branch(Check *c, State *s, const IrStmt *stmt, const Word *key,
                  const IrBlock *tail) {
  size_t n = c->fn->local_count;
  State out = {0};
  int conditional = stmt->kind == IR_STMT_IF;
  if (key->refs || key->hi >= (conditional ? 2u : stmt->arm_count))
    return refuse(c, conditional ? "REFUSE_FLAG" : "REFUSE_INDEX");
  if (key->lo == key->hi)
    return arm(c, s, stmt, key->lo) && execute(c, s, tail);
  for (uint64_t k = key->lo; k <= key->hi; k++) {
    State path = *s;
    path.locals = reserve(c, (n + 1u) * sizeof *path.locals);
    if (!path.locals) return 0;
    memcpy(path.locals, s->locals, n * sizeof *path.locals);
    if (!select_tag(c, &path, stmt->expr, k)) {
      if (c->error) return 0;
      continue;
    }
    if (!arm(c, &path, stmt, k) || !execute(c, &path, tail)) return 0;
    if (!out.locals) {
      out = path;
    } else {
      if (path.words > out.words) out.words = path.words;
      for (size_t j = 0; j < n; j++)
        out.locals[j] = join(c, out.locals[j], path.locals[j]);
      if (c->error) return 0;
    }
  }
  if (!out.locals) return refuse(c, "REFUSE_INDEX");
  *s = out;
  return 1;
}

static int allocate(Check *c, State *s, const IrStmt *stmt) {
  const Word **fields;
  Word *addr;
  Block *p;
  if (stmt->field_count > IR_WORDS - s->words) return refuse(c, "REFUSE_HEAP");
  s->words += (unsigned)stmt->field_count;
  s->locals[stmt->local] = NULL;
  fields = reserve(c, stmt->field_count * sizeof *fields);
  if (!fields) return 0;
  for (size_t i = 0; i < stmt->field_count; i++) {
    const Word *w = value(c, s, stmt->fields[i]);
    if (!w) return 0;
    if (!i && (w->refs || w->lo != w->hi)) return refuse(c, "REFUSE_INDEX");
    if (i && !(i & 1u) && (w->refs || w->hi > 1)) return refuse(c, "REFUSE_FLAG");
    fields[i] = w;
  }
  addr = range(c, 0, 0);
  p = reserve(c, sizeof *p);
  if (!addr || !p) return 0;
  p->fields = fields;
  p->size = stmt->field_count;
  addr->refs = p;
  s->locals[stmt->local] = addr;
  return 1;
}

static int step(Check *c) {
  return ++c->steps <= IR_MAX_STEPS || refuse(c, "REFUSE_BUDGET");
}

static int repeat(Check *c, State *s, const IrStmt *stmt, const Word *count) {
  const Word *flag;
  if (count->refs || count->hi != count->lo || count->hi > IR_WORDS)
    return refuse(c, "REFUSE_LOOP");
  for (uint64_t i = 0; i < count->hi; i++) {
    if (!step(c)) return 0;
    if (stmt->kind == IR_STMT_WHILE) {
      flag = s->locals[stmt->local];
      if (!flag || flag->refs || flag->hi > 1 || flag->hi != flag->lo)
        return refuse(c, "REFUSE_FLAG");
      if (!flag->lo) break;
    }
    if (!execute(c, s, &stmt->body)) return 0;
  }
  if (stmt->walk) {
    flag = s->locals[stmt->local];
    if (!flag || flag->refs || flag->hi != 0) return refuse(c, "REFUSE_LOOP");
  }
  s->locals[stmt->counter] = NULL;
  return !c->error;
}

static int execute(Check *c, State *s, const IrBlock *block) {
  for (size_t i = 0; i < block->count; i++) {
    const IrStmt *stmt = block->items[i];
    const Word *v = NULL;
    if (!step(c)) return 0;
    if (stmt->kind != IR_STMT_ALLOC && !(v = value(c, s, stmt->expr))) return 0;
    switch (stmt->kind) {
    case IR_STMT_SET:
      s->locals[stmt->local] = v;
      break;
    case IR_STMT_ALLOC:
      if (!allocate(c, s, stmt)) return 0;
      break;
    case IR_STMT_IF:
    case IR_STMT_SWITCH: {
      IrBlock tail = {0};
      /* A join loses the correlation between tag and payload. Check a
         final optional return in each arm of the preceding test. */
      if (i + 2u == block->count && block->items[i + 1]->kind == IR_STMT_RETURN &&
          block->items[i + 1]->present) {
        tail.items = block->items + ++i;
        tail.count = 1;
      }
      if (!branch(c, s, stmt, v, &tail)) return 0;
      break;
    }
    case IR_STMT_WHILE:
    case IR_STMT_REPEAT:
      if (!repeat(c, s, stmt, v)) return 0;
      break;
    case IR_STMT_TRAP:
      return refuse(c, "REFUSE_TRAP");
    case IR_STMT_RETURN:
      if (v->refs) return refuse(c, "REFUSE_BOUNDS");
      if (c->fn->result == IR_SCALAR_FLAG && v->hi > 1) return refuse(c, "REFUSE_FLAG");
      if (stmt->present) {
        const Word *tag = value(c, s, stmt->present);
        if (!tag || tag->refs || tag->hi > 1) return refuse(c, "REFUSE_FLAG");
        if (!tag->lo && v->hi) return refuse(c, "REFUSE_PAYLOAD");
      }
      if (stmt->demand) {
        v = value(c, s, stmt->demand);
        if (!v || v->refs || v->hi) return refuse(c, "REFUSE_DEMAND");
      }
      break;
    }
  }
  return !c->error;
}

const char *ir_verify(const IrFunc *fn, IrBudget *max) {
  Check c = {0};
  unsigned inputs = 1, work = 0;
  memset(max, 0, sizeof *max);
  c.fn = fn;
  c.max = max;
  if (!fn || !fn->name || !*fn->name || fn->param_count > IR_MAX_ARGS ||
      (fn->param_count && (!fn->bounds || !fn->params)) ||
      fn->param_count > fn->local_count || (unsigned)fn->result > IR_SCALAR_FLAG ||
      (unsigned)fn->optional > 1) return "REFUSE_IR";
  if (fn->local_count > IR_MAX_LOCALS) return "REFUSE_STACK";
  if (!structure(&c, &fn->body, 0, 1)) return c.error;
  for (size_t i = 0; i < fn->param_count; i++) {
    uint64_t b = fn->bounds[i];
    if ((unsigned)fn->params[i] > IR_SCALAR_FLAG ||
        (fn->params[i] == IR_SCALAR_FLAG && b != 2)) return "REFUSE_FLAG";
    if (c.loops) {
      if (!b || b > IR_MAX_INPUTS / inputs) return "REFUSE_LOOP";
      inputs *= (unsigned)b;
    }
  }
  max->inputs = inputs;
  for (unsigned i = 0; i < inputs; i++) {
    State s = {0};
    uint64_t index = i;
    arena_init(&c.arena, (size_t)64 << 20);
    s.locals = reserve(&c, (fn->local_count + 1u) * sizeof *s.locals);
    c.steps = 0;
    for (size_t j = 0; j < fn->param_count && !c.error; j++) {
      uint64_t b = fn->bounds[j];
      if (c.loops) {
        s.locals[j] = range(&c, index % b, index % b);
        index /= b;
      } else {
        s.locals[j] = range(&c, 0, b ? b - 1u : UINT64_MAX);
      }
    }
    if (!c.error && !execute(&c, &s, &fn->body)) refuse(&c, "REFUSE_IR");
    arena_release(&c.arena);
    if (c.error) return c.error;
    if (s.words > max->words) max->words = s.words;
    if (c.steps > max->steps) max->steps = c.steps;
    work += c.steps;
    if (work > 16u * IR_MAX_STEPS) return "REFUSE_BUDGET";
  }
  return NULL;
}
