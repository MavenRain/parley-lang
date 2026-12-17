/* Specialize a B8 entry at each permitted input length. A fresh neutral
   carries the local holding its value. Every suspended frame, result
   and cursor has a fixed local. No closure crosses the boundary. */
#include "flow.h"
#include "front/data.h"
#include "front/text.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint32_t at, bound;
} Prefix;

typedef struct {
  Machine *m;
  Flow *f;
  uint32_t next, capacity, data_cap, watches;
  Prefix *prefixes;
  uint32_t prefix_count, prefix_cap;
  uint32_t lease[FLOW_WATCHES];
  uint32_t repeat, arena, branches, links;
  uint32_t dependency, carried[FLOW_LOCALS];
  int observing;
  int failed;
} Builder;

typedef struct {
  uint32_t result;
  const Value *term;
  int instant;
} Job;

static uint32_t refuse(Builder *b, const char *code, const char *why) {
  b->failed = 1;
  if (!b->m->diag->set) diag_fail(b->m->diag, code, b->m->def, "%s", why);
  return 0;
}

static uint32_t reserve_error(Builder *b) {
  return refuse(b, "WASM_RESERVE", "entry exceeds the fixed memory, stack or work envelope");
}

static uint32_t residual(Builder *b) {
  return refuse(b, "REFUSE_RESIDUAL", "cannot prove a demanded workflow operation");
}

static int grow(Builder *b, void **base, uint32_t *cap, uint32_t len,
                uint32_t max, size_t width) {
  if (b->failed || len > max) return reserve_error(b);
  if (len <= *cap) return 1;
  uint32_t n = *cap ? *cap : 256;
  while (n < len) n = n <= max / 2u ? n * 2u : max;
  void *p = realloc(*base, (size_t)n * width);
  if (!p) return refuse(b, "OOM", "no room for the workflow");
  *cap = n;
  *base = p;
  return 1;
}

static void emit(Builder *b, FlowOp op, uint32_t dst, uint32_t a, uint32_t x, uint32_t y) {
  Flow *f = b->f;
  void *p = f->code;
  if (!grow(b, &p, &b->capacity, f->count + 1, FLOW_CODE, sizeof *f->code)) return;
  f->code = p;
  FlowIns i = {op, dst, a, x, y};
  f->code[f->count++] = i;
}

static uint32_t local(Builder *b) {
  if (b->next >= FLOW_LOCALS || b->failed) return reserve_error(b);
  uint32_t r = b->next++;
  if (b->f->locals < b->next) b->f->locals = b->next;
  return r;
}

static uint32_t ins(Builder *b, FlowOp op, uint32_t a, uint32_t x) {
  uint32_t dest = local(b);
  emit(b, op, dest, a, x, 0);
  return dest;
}

static uint32_t imm(Builder *b, uint32_t n) {
  return ins(b, F_CONST, n, 0);
}

static void set(Builder *b, uint32_t dest, uint32_t source) {
  emit(b, F_MOVE, dest, source, 0, 0);
}

static uint32_t load(Builder *b, uint32_t ptr, uint32_t off) {
  return ins(b, F_LOAD, ptr, off);
}

static void put(Builder *b, uint32_t ptr, uint32_t off, uint32_t src) {
  emit(b, F_STORE, 0, ptr, off, src);
}

static void when(Builder *b, uint32_t test) {
  emit(b, F_IF, 0, test, 0, 0);
}

static void unless(Builder *b, uint32_t value) {
  when(b, ins(b, F_EQ, value, F_ZERO));
}

static void otherwise(Builder *b) {
  emit(b, F_ELSE, 0, 0, 0, 0);
}

static void end(Builder *b) {
  emit(b, F_END, 0, 0, 0, 0);
}

static void ret(Builder *b, uint32_t value) {
  emit(b, F_RETURN, 0, value, 0, 0);
}

static void reject_if(Builder *b, uint32_t cond) {
  when(b, cond);
  ret(b, imm(b, (uint32_t)-2));
  end(b);
}

static uint32_t align4(uint32_t n) {
  return (n + 3u) & ~3u;
}

/* Constants occupy [FLOW_BASE, size). A data segment ends before any
   argument bytes. Offsets are checked before indexing the host buffer. */
static uint32_t space(Builder *b, uint32_t n) {
  Flow *f = b->f;
  if (n > FLOW_DATA_MAX - f->size) return reserve_error(b);
  uint32_t off = f->size, next = off + align4(n);
  void *p = f->data;
  if (!grow(b, &p, &b->data_cap, next, FLOW_DATA_MAX, 1)) return 0;
  f->data = p;
  memset(f->data + off, 0, next - off);
  f->size = next;
  return off;
}

static void word(Builder *b, uint32_t p, uint32_t v) {
  if (!b->failed && p <= b->f->size - 4)
    for (unsigned k = 0; k < 4; ++k) b->f->data[p+k] = (unsigned char)(v >> (8*k));
  else reserve_error(b);
}

static uint32_t literal(Builder *b, TextSpan s) {
  if (s.len > TEXT_BYTES_MAX || !text_valid(s.data, s.len)) return residual(b);
  uint32_t ptr = space(b, 8u + (uint32_t)s.len);
  if (!ptr) return 0;
  word(b, ptr, (uint32_t)s.len);
  word(b, ptr+4, ptr+8);
  if (s.len) memcpy(b->f->data + ptr + 8, s.data, s.len);
  return ptr;
}

/* The single monotone cursor also protects references retained in
   state and across joins. Account for every invocation of an observer,
   even if it allocates on every event and keeps its whole history. */
static uint32_t alloc_value(Builder *b, uint32_t n) {
  if (n > FLOW_BYTES || b->failed) return reserve_error(b);
  n = align4(n);
  uint64_t need = (uint64_t)n * b->repeat;
  if (need > FLOW_BYTES - b->arena) return reserve_error(b);
  b->arena += (uint32_t)need;
  uint32_t p = ins(b, F_MOVE, F_HEAP, 0);
  emit(b, F_ADD, F_HEAP, F_HEAP, imm(b, n), 0);
  return p;
}

static uint32_t cell(Builder *b, uint32_t tag, uint32_t fields) {
  if (fields > 256) return reserve_error(b);
  uint32_t ptr = alloc_value(b, 4 + fields * 4);
  put(b, ptr, 0, tag);
  return ptr;
}

static uint32_t field(Builder *b, uint32_t ptr, uint32_t index) {
  if (index >= 256) return residual(b);
  return load(b, ptr, 4 + index * 4);
}

static const Value *sym(Builder *b, uint32_t r) {
  return r && !b->failed ? val_var(b->m, r) : NULL;
}

static uint32_t expr(Builder *b, const Value *v, unsigned depth);
static Job task(Builder *b, const Value *v, unsigned depth);

/* A nested traversal must not range over an accumulator that can grow
   on the next iteration. Locals are allocated in lexical order, so the
   lowest active accumulator captures the outermost such dependency. */
static void depend(Builder *b, uint32_t acc) {
  if (acc && (!b->dependency || acc < b->dependency)) b->dependency = acc;
}

static uint32_t input_expr(Builder *b, const Value *v, unsigned depth, uint32_t *dependency) {
  uint32_t saved = b->dependency;
  b->dependency = 0;
  uint32_t result = expr(b, v, depth);
  *dependency = b->dependency;
  depend(b, saved);
  return result;
}

/* Data has no runtime type or proof fields. In particular, the first
   stored field of Ok is the reply, after erasing both type arguments. */
static int shape(Machine *m, const Value *v, uint32_t *tag, uint32_t *skip) {
  *tag = *skip = 0;
  if (!v || v->kind != VAL_OP) return 0;
  if (v->op == OP_CTOR && v->inst < m->ctor_count) {
    const CtorInfo *c = &m->ctors[v->inst];
    const FamilyInfo *f = &m->families[c->family];
    *skip = f->param_count;
    *tag = v->inst - f->first_ctor;
    return !c->interval_count && *tag < f->ctor_count && v->argc == *skip + c->field_count;
  }
  *tag = v->op == OP_FLAG_NO || v->op == OP_INR || v->op == OP_SOME || v->op == OP_CONS;
  if (v->op == OP_FLAG_YES || v->op == OP_FLAG_NO || v->op == OP_UNIT_VAL ||
      v->op == OP_NONE || v->op == OP_NIL) return v->argc == 0;
  if (v->op == OP_INL || v->op == OP_INR || v->op == OP_SOME) return v->argc == 1;
  return (v->op == OP_PAIR || v->op == OP_CONS) && v->argc == 2;
}

/* Match exactly one point. Recursive input spines are specialized by
   the normalizer. A residual recursive motive has no loop proof here. */
static Job match(Builder *b, const Value *v, unsigned depth, int effects) {
  Job out = {0};
  Machine *m = b->m;
  const Value *test = NULL;
  const FamilyInfo *family = NULL;
  uint32_t start = 0, count = 0;
  if ((v->op == OP_FLAG_IF || v->op == OP_FIN_CASE) && v->argc >= 2) {
    test = v->args[0];
    start = 1;
    count = v->argc - 1;
  } else if ((v->op == OP_EITHER || v->op == OP_OPTION_ELIM) && v->argc == 3) {
    test = v->args[2];
    count = 2;
  } else if ((v->op == OP_FOLD_FAMILY || v->op == OP_ELIM) && v->argc >= 3) {
    start = v->op == OP_ELIM;
    test = v->args[v->argc - 1];
    count = v->argc - 2;
    if (!start || v->field) {
      uint32_t id = start ? v->field - 1 : v->inst;
      if (id < m->family_count) family = &m->families[id];
      if (!family || family->block_count != 1 || family->ctor_count != count) test = NULL;
    } else if (count > 2) test = NULL;
  }
  if (!test || count > 64 || depth >= TASK_DEPTH_MAX) {
    residual(b);
    return out;
  }

  /* A suspended alternative retains its scrutinee. In a pure handler
     each call has new arguments, so it must recompute the discriminant. */
  uint32_t ptr = local(b);
  if (effects) unless(b, ptr);
  uint32_t dependency;
  set(b, ptr, input_expr(b, test, depth+1, &dependency));
  if (effects) end(b);
  uint32_t tag = load(b, ptr, 0);
  if (v->op == OP_FIN_CASE) reject_if(b, load(b, ptr, 4));
  reject_if(b, ins(b, F_GT, tag, imm(b, count-1)));
  out.result = local(b);
  uint32_t before = b->arena, peak = before;
  for (uint32_t i = 0; i < count && !b->failed; ++i) {
    when(b, ins(b, F_EQ, tag, imm(b, i)));
    b->arena = before;
    const Value *arm = v->args[start+i];
    uint32_t fields = 0;
    if (family) {
      const CtorInfo *c = &m->ctors[family->first_ctor+i];
      if (c->interval_count || c->field_count > 256) residual(b);
      fields = c->field_count;
      for (uint32_t j = 0; !b->failed && j < fields; ++j)
        if (c->fields[j].recursive || c->fields[j].path || c->fields[j].fun) residual(b);
    } else if (v->op == OP_EITHER || (v->op == OP_OPTION_ELIM && i) ||
               (v->op == OP_ELIM && count == 2)) fields = 1;
    for (uint32_t j = 0; !b->failed && arm && j < fields; ++j) {
      uint32_t part = field(b, ptr, j);
      b->carried[part] = dependency;
      arm = apply_value(m, arm, sym(b, part));
    }
    if (effects) {
      Job choice = task(b, arm, depth+1);
      set(b, out.result, choice.result);
      out.instant |= choice.instant;
    } else set(b, out.result, expr(b, arm, depth+1));
    if (peak < b->arena) peak = b->arena;
    end(b);
  }
  b->arena = peak;
  out.term = sym(b, out.result);
  return out;
}

/* Ordering = Less | Equal | Greater. Only enter the byte loop for a
   nonempty common prefix. Equal prefixes are ordered by byte count. */
static uint32_t order(Builder *b, uint32_t a, uint32_t x) {
  uint32_t one = imm(b, 1);
  uint32_t lt = ins(b, F_LT, a, x);
  uint32_t gt = ins(b, F_GT, a, x);
  return ins(b, F_ADD, ins(b, F_SUB, one, lt), gt);
}

static void comparison_loop(Builder *b, const Value *v) {
  /* min(len, other) cannot exceed either literal's UTF-8 byte length.
     F_LOOP requires a positive limit. The min guard skips empty prefixes. */
  uint32_t bound = TEXT_BYTES_MAX;
  for (unsigned i = 0; i < 2 && !b->failed; ++i) {
    const Value *arg = v->args[i];
    if (arg->kind == VAL_TEXT && arg->text.len < bound) bound = (uint32_t)arg->text.len;
  }
  uint32_t at = b->f->count;
  emit(b, F_LOOP, local(b), TEXT_BYTES_MAX, 0, 0);
  if (bound == TEXT_BYTES_MAX || b->failed) return;
  void *p = b->prefixes;
  if (!grow(b, &p, &b->prefix_cap, b->prefix_count + 1, FLOW_CODE, sizeof(Prefix))) return;
  b->prefixes = p;
  b->prefixes[b->prefix_count++] = (Prefix){at, bound ? bound : 1u};
}

/* Keep byte-for-byte scan compatibility for existing images. If the
   original bounds fail, only shorten recorded literal loops and require
   the same complete verification, including the 20M visit ceiling. */
static int verify_bounds(Builder *b) {
  if (flow_verify(b->f)) return 1;
  if (!b->prefix_count) return 0;
  for (uint32_t i = 0; i < b->prefix_count; ++i) {
    Prefix p = b->prefixes[i];
    b->f->code[p.at].a = p.bound;
  }
  return flow_verify(b->f);
}

static uint32_t compare_text(Builder *b, uint32_t lhs, uint32_t rhs, const Value *v) {
  uint32_t len = load(b, lhs, 0), other = load(b, rhs, 0);
  uint32_t a = load(b, lhs, 4), x = load(b, rhs, 4);
  uint32_t max = imm(b, TEXT_BYTES_MAX);
  reject_if(b, ins(b, F_GT, len, max));
  reject_if(b, ins(b, F_GT, other, max));
  uint32_t min = ins(b, F_MOVE, len, 0);
  when(b, ins(b, F_LT, other, len));
  set(b, min, other);
  end(b);
  uint32_t result = order(b, len, other);
  when(b, min);
  comparison_loop(b, v);
  uint32_t l = ins(b, F_BYTE, a, 0), r = ins(b, F_BYTE, x, 0);
  uint32_t same = ins(b, F_EQ, l, r);
  unless(b, same);
  set(b, result, order(b, l, r));
  end(b);
  uint32_t one = imm(b, 1);
  emit(b, F_ADD, a, a, one, 0);
  emit(b, F_ADD, x, x, one, 0);
  emit(b, F_SUB, min, min, one, 0);
  uint32_t more = ins(b, F_NE, min, F_ZERO);
  emit(b, F_REPEAT, 0, ins(b, F_AND, same, more), 0, 0);
  end(b);
  return cell(b, result, 0);
}

/* A dynamic list can only refer to cons cells already constructed in
   this specialization. Payloads from read contain no lists. Count both
   arms of alternatives and every repeated allocation. Do not use this
   bound in a recurrent observer whose future cells are still unknown. */
static void count_link(Builder *b) {
  if (b->repeat > FLOW_STEPS - b->links) reserve_error(b);
  else b->links += b->repeat;
}

static uint32_t fold_list(Builder *b, const Value *v, unsigned depth) {
  if (b->observing) return residual(b);
  uint32_t dependency;
  uint32_t cur = ins(b, F_MOVE, input_expr(b, v->args[2], depth+1, &dependency), 0);
  if (dependency) return residual(b);
  uint32_t bound = b->links;
  uint32_t acc = ins(b, F_MOVE, expr(b, v->args[1], depth+1), 0);
  if (!bound) {
    reject_if(b, load(b, cur, 0));
    return acc;
  }
  if (bound > FLOW_STEPS / b->repeat) return reserve_error(b);
  /* Keep pointers, never a second copy of each event or reply. */
  uint32_t base = alloc_value(b, 4u * bound);
  uint32_t top = ins(b, F_MOVE, base, 0), four = imm(b, 4);
  when(b, load(b, cur, 0));
  emit(b, F_LOOP, local(b), bound, 0, 0);
  reject_if(b, ins(b, F_NE, load(b, cur, 0), imm(b, 1)));
  put(b, top, 0, field(b, cur, 0));
  emit(b, F_ADD, top, top, four, 0);
  set(b, cur, field(b, cur, 1));
  emit(b, F_REPEAT, 0, load(b, cur, 0), 0, 0);
  emit(b, F_LOOP, local(b), bound, 0, 0);
  emit(b, F_SUB, top, top, four, 0);
  const Value *fn = apply_value(b->m, v->args[0], sym(b, load(b, top, 0)));
  const Value *body = fn ? apply_value(b->m, fn, sym(b, acc)) : NULL;
  b->carried[acc] = acc;
  b->repeat *= bound;
  set(b, acc, expr(b, body, depth+1));
  b->repeat /= bound;
  b->carried[acc] = 0;
  if (b->dependency == acc) b->dependency = 0;
  emit(b, F_REPEAT, 0, ins(b, F_NE, top, base), 0, 0);
  end(b);
  return acc;
}

static uint32_t expr(Builder *b, const Value *v, unsigned depth) {
  if (b->failed) return 0;
  if (!v || b->m->diag->set || depth >= TASK_DEPTH_MAX) return residual(b);
  if (v->kind == VAL_VAR) {
    if (v->nat < F_RESERVED || v->nat >= b->next) return residual(b);
    depend(b, b->carried[v->nat]);
    return (uint32_t)v->nat;
  }
  if (v->kind == VAL_TEXT) return imm(b, literal(b, v->text));
  if (v->kind == VAL_NAT) {
    uint32_t p = space(b, 8);
    word(b, p, (uint32_t)v->nat);
    word(b, p + 4, (uint32_t)(v->nat >> 32));
    return imm(b, p);
  }
  uint32_t tag, skip;
  if (shape(b->m, v, &tag, &skip)) {
    if (v->op == OP_CONS) count_link(b);
    uint32_t ptr = cell(b, imm(b, tag), v->argc - skip);
    for (uint32_t i = skip; i < v->argc && !b->failed; ++i) {
      uint32_t arg = expr(b, v->args[i], depth+1);
      put(b, ptr, 4 + 4 * (i - skip), arg);
    }
    return ptr;
  }
  if (v->kind != VAL_STUCK) return residual(b);
  if (v->op == OP_FOLD_LIST && v->argc == 3) return fold_list(b, v, depth);
  if ((v->op == OP_FIRST || v->op == OP_SECOND || v->op == OP_PROJ) && v->argc == 1) {
    uint32_t idx = v->op == OP_PROJ ? v->field : (uint32_t)(v->op == OP_SECOND);
    if (v->op == OP_PROJ &&
        (v->inst >= b->m->ctor_count || idx >= b->m->ctors[v->inst].field_count))
      return residual(b);
    return field(b, expr(b, v->args[0], depth+1), idx);
  }
  if (v->op == OP_LENGTH && v->argc == 1) {
    uint32_t text = expr(b, v->args[0], depth+1);
    uint32_t nat = alloc_value(b, 8);
    put(b, nat, 0, load(b, text, 0));
    put(b, nat, 4, F_ZERO);
    uint32_t count = cell(b, F_ZERO, 1);
    put(b, count, 4, nat);
    return count;
  }
  if ((v->op == OP_NAT_EQ || v->op == OP_NAT_LE || v->op == OP_COMPARE) && v->argc == 2) {
    uint32_t left = expr(b, v->args[0], depth+1);
    uint32_t right = expr(b, v->args[1], depth+1);
    if (v->op == OP_COMPARE) return compare_text(b, left, right, v);
    uint32_t yes = ins(b, v->op == OP_NAT_EQ ? F_NAT_EQ : F_NAT_LE, left, right);
    return cell(b, ins(b, F_EQ, yes, F_ZERO), 0);
  }
  if (v->op == OP_NONZERO_VALUE && v->argc == 1) return expr(b, v->args[0], depth+1);
  if (v->op == OP_FIN_VALUE && v->argc == 2) return expr(b, v->args[1], depth+1);
  /* This refuses all other residual operations, including arithmetic
     without its own verifier and open decoders. Never erase a demand. */
  return match(b, v, depth, 0).result;
}

/* Comparison of pure, simultaneous points follows the S5 structural
   order. A dynamic tie with no proof of this order is refused. */
static int earlier(Builder *b, const Value *x, const Value *y, unsigned depth) {
  Machine *m = b->m;
  if (b->failed) return 0;
  if (!x || !y || !m->fuel || depth >= TASK_DEPTH_MAX) return (int)residual(b);
  --m->fuel;
  if (x == y) return 0;
  if (x->kind == VAL_NAT && y->kind == VAL_NAT) return (x->nat > y->nat) - (x->nat < y->nat);
  if (x->kind == VAL_TEXT && y->kind == VAL_TEXT) return text_order(x->text, y->text);
  uint32_t tx, ty, sx, sy;
  if (!shape(m, x, &tx, &sx) || !shape(m, y, &ty, &sy)) return (int)residual(b);
  if (x->op != y->op || x->inst != y->inst) {
    const char *a = op_name(m, x->op, x->inst, x->field);
    const char *z = op_name(m, y->op, y->inst, y->field);
    int cmp = strcmp(a, z);
    if (cmp) return cmp;
    if (x->op != y->op) return x->op < y->op ? -1 : 1;
    return x->inst < y->inst ? -1 : 1;
  }
  if (x->argc != y->argc || sx != sy) return (int)residual(b);
  for (uint32_t j = sx; j < x->argc; ++j) {
    int cmp = earlier(b, x->args[j], y->args[j], depth+1);
    if (cmp || b->failed) return cmp;
  }
  return 0;
}

static uint32_t descriptor(Builder *b, const Value *agent, TurnLimits limits, uint32_t fuel) {
  Flow *f = b->f;
  uint32_t provider, mode, skip;
  if (!shape(b->m, agent, &provider, &skip) || skip || agent->argc != 2 ||
      provider > 2 || agent->args[0]->kind != VAL_TEXT ||
      !shape(b->m, agent->args[1], &mode, &skip) || mode > 1 || skip ||
      f->turn_count >= FLOW_WATCHES) return residual(b);
  f->providers |= 1u << provider;
  uint32_t model = literal(b, agent->args[0]->text);
  uint32_t off = space(b, FLOW_DESC);
  /* Keep the ABI 1 imports, record layout and one-shot descriptor.
     A serial site requires descriptor version 2 with an explicit cap. */
  uint32_t version = fuel > 1 ? 2u | (fuel << 24) : FLOW_ABI;
  if (fuel > 1) f->serial = 1;
  word(b, off, version | (provider << 8) | (mode << 16));
  word(b, off+4, model);
  word(b, off+8, limits.turn_ms);
  word(b, off+12, limits.reply_bytes);
  word(b, off+16, limits.event_bytes);
  word(b, off+20, limits.events);
  word(b, off+24, limits.cleanup_ms);
  f->turns[f->turn_count++] = off;
  return off;
}

static uint32_t receive(Builder *b, uint32_t lease, uint32_t limit, uint32_t kind) {
  uint32_t bytes = FLOW_HEADER + limit;
  uint32_t ptr = alloc_value(b, bytes);
  uint32_t read = local(b);
  emit(b, F_CALL_READ, read, lease, ptr, imm(b, bytes));
  reject_if(b, ins(b, F_NE, read, imm(b, kind)));
  reject_if(b, ins(b, F_NE, load(b, ptr, 0), imm(b, FLOW_ABI)));
  reject_if(b, ins(b, F_NE, load(b, ptr, 4), read));
  reject_if(b, ins(b, F_NE, load(b, ptr, 8), lease));
  reject_if(b, ins(b, F_GT, load(b, ptr, 12), imm(b, limit)));
  return ins(b, F_ADD, ptr, imm(b, 16));
}

static uint32_t observe(Builder *b, const Value *handler, uint32_t state,
                        uint32_t value, unsigned depth) {
  if (b->failed) return 0;
  const Value *fn = apply_value(b->m, handler, sym(b, state));
  b->observing = 1;
  uint32_t result = expr(b, fn ? apply_value(b->m, fn, sym(b, value)) : NULL, depth+1);
  b->observing = 0;
  return result;
}

static void launch(Builder *b, uint32_t lease, uint32_t desc, uint32_t request) {
  emit(b, F_CALL_START, lease, desc, request, 0);
  reject_if(b, ins(b, F_EQ, lease, F_ZERO));
  reject_if(b, ins(b, F_GT, lease, imm(b, 0x4040)));
}

static Job watch(Builder *b, const Value *v, unsigned depth) {
  Job out = {0};
  const Value *const *a = v->args;
  TurnLimits l;
  if (v->argc != 6 || !turn_limits(b->m, a[2], &l) || b->watches >= FLOW_WATCHES) {
    residual(b);
    return out;
  }
  uint32_t desc = descriptor(b, a[0], l, 1);
  uint32_t lease = local(b), state = local(b), remaining = local(b);
  b->lease[b->watches++] = lease;
  out.result = local(b);
  out.term = sym(b, out.result);

  /* A step visits a watch in exactly one of three states: ready to
     start, waiting for its own lease, or already completed. */
  unless(b, out.result);
  unless(b, lease);
  set(b, state, expr(b, a[3], depth+1));
  set(b, remaining, imm(b, l.events));
  uint32_t request = expr(b, a[1], depth+1);
  launch(b, lease, desc, request);
  otherwise(b);
  uint32_t ready = ins(b, F_SHR, F_READY, imm(b, 1));
  when(b, ins(b, F_EQ, ready, lease));
  uint32_t terminal = ins(b, F_AND, F_READY, imm(b, 1));
  set(b, F_READY, F_ZERO);
  when(b, terminal);
  uint32_t value = receive(b, lease, l.reply_bytes, 2);
  set(b, lease, F_ZERO);
  set(b, out.result, observe(b, a[5], state, value, depth));
  otherwise(b);
  reject_if(b, ins(b, F_EQ, remaining, F_ZERO));
  if (l.events) {
    b->repeat = l.events;
    emit(b, F_SUB, remaining, remaining, imm(b, 1), 0);
    uint32_t event = receive(b, lease, l.event_bytes, 1);
    set(b, state, observe(b, a[4], state, event, depth));
    b->repeat = 1;
  }
  end(b);
  end(b);
  end(b);
  end(b);
  return out;
}

/* A private tail is writable only while building the result. Neither
   the transition nor an observer can reach this list until completion. */
typedef struct { uint32_t head, tail; } Spine;

static void append_item(Builder *b, Spine list, uint32_t nil, uint32_t item) {
  count_link(b);
  uint32_t link = cell(b, imm(b, 1), 2);
  put(b, link, 4, item);
  put(b, link, 8, nil);
  when(b, list.tail);
  put(b, list.tail, 8, link);
  otherwise(b);
  set(b, list.head, link);
  end(b);
  set(b, list.tail, link);
}

static Job conversation(Builder *b, const Value *v, unsigned depth) {
  Job out = {0};
  const Value *const *a = v->args;
  const Value *d = a[4];
  TurnLimits l;
  int keep = v->op == OP_WATCH_DIALOG;
  if (!val_is(d, OP_DIALOG_INTRO) || a[3]->kind != VAL_NAT || !a[3]->nat ||
      a[3]->nat > TASK_PROMPTS_MAX || !turn_limits(b->m, a[2], &l) ||
      b->watches >= FLOW_WATCHES) {
    residual(b);
    return out;
  }
  uint32_t n = (uint32_t)a[3]->nat;
  uint32_t desc = descriptor(b, a[0], l, n);
  uint32_t lease = local(b), request = local(b), fuel = local(b), state = local(b);
  uint32_t seed = local(b), remaining = local(b), result = local(b);
  Spine replies = {local(b), local(b)}, summaries = {0};
  if (keep) {
    summaries.head = local(b);
    summaries.tail = local(b);
  }
  b->lease[b->watches++] = lease;
  out.result = keep ? local(b) : result;
  out.term = sym(b, out.result);
  unless(b, out.result);
  unless(b, fuel);
  uint32_t nil = cell(b, F_ZERO, 0);
  set(b, fuel, imm(b, n));
  set(b, request, expr(b, a[1], depth+1));
  if (n > 1) set(b, state, expr(b, d->args[2], depth+1));
  end(b);

  when(b, lease);
  uint32_t ready = ins(b, F_SHR, F_READY, imm(b, 1));
  when(b, ins(b, F_EQ, ready, lease));
  uint32_t terminal = ins(b, F_AND, F_READY, imm(b, 1));
  set(b, F_READY, F_ZERO);
  when(b, terminal);
  b->repeat = n;
  uint32_t value = receive(b, lease, l.reply_bytes, 2);
  set(b, lease, F_ZERO);
  emit(b, F_SUB, fuel, fuel, imm(b, 1), 0);
  if (keep) append_item(b, summaries, nil, observe(b, a[7], seed, value, depth));
  /* An Err carries the same Fault pointer for every Result type. */
  when(b, load(b, value, 0));
  set(b, result, value);
  otherwise(b);
  uint32_t reply = field(b, value, 0);
  append_item(b, replies, nil, reply);
  if (n > 1) {
    when(b, fuel);
    b->repeat = n-1;
    uint32_t next = observe(b, d->args[1], state, reply, depth);
    when(b, load(b, next, 0));
    uint32_t pair = field(b, next, 0);
    set(b, request, field(b, pair, 0));
    set(b, state, field(b, pair, 1));
    otherwise(b);
    set(b, fuel, F_ZERO);
    end(b);
    end(b);
  }
  b->repeat = 1;
  unless(b, fuel);
  set(b, result, cell(b, F_ZERO, 1));
  put(b, result, 4, replies.head);
  end(b);
  end(b);
  if (keep) {
    when(b, result);
    set(b, out.result, cell(b, F_ZERO, 2));
    put(b, out.result, 4, result);
    put(b, out.result, 8, summaries.head);
    end(b);
  }
  otherwise(b);
  reject_if(b, ins(b, F_EQ, remaining, F_ZERO));
  if (l.events) {
    b->repeat = n * l.events;
    emit(b, F_SUB, remaining, remaining, imm(b, 1), 0);
    uint32_t event = receive(b, lease, l.event_bytes, 1);
    if (keep) set(b, seed, observe(b, a[6], seed, event, depth));
  }
  end(b);
  end(b);
  end(b);

  /* The sole start site is reached initially and immediately after a
     successful continuing step, before any other scheduling decision. */
  unless(b, result);
  unless(b, lease);
  b->repeat = n;
  if (keep) set(b, seed, expr(b, a[5], depth+1));
  set(b, remaining, imm(b, l.events));
  launch(b, lease, desc, request);
  b->repeat = 1;
  end(b);
  end(b);
  end(b);
  return out;
}

static void cancel(Builder *b, uint32_t from, uint32_t until) {
  for (uint32_t i = from; i < until && !b->failed; ++i) {
    uint32_t lease = b->lease[i];
    when(b, lease);
    reject_if(b, ins(b, F_CALL_CANCEL, lease, 0));
    set(b, lease, F_ZERO);
    end(b);
  }
}

static Job task(Builder *b, const Value *v, unsigned depth) {
  Job out = {0};
  if (b->failed) return out;
  if (!v || depth >= TASK_DEPTH_MAX || ++b->branches > TASK_NODES_MAX) {
    reserve_error(b);
    return out;
  }
  if (v->kind == VAL_STUCK) return match(b, v, depth, 1);
  if (val_is(v, OP_WATCH)) return watch(b, v, depth);
  if (val_is(v, OP_CONVERSE) || val_is(v, OP_WATCH_DIALOG)) return conversation(b, v, depth);
  if (v->argc != 2 || !(val_is(v, OP_THEN) || val_is(v, OP_BOTH) ||
                        val_is(v, OP_RACE) || val_is(v, OP_DONE))) {
    residual(b);
    return out;
  }
  out.result = local(b);
  unless(b, out.result);
  if (v->op == OP_DONE) {
    out.instant = 1;
    out.term = v->args[1];
    set(b, out.result, expr(b, out.term, depth+1));
    end(b);
    return out;
  }

  /* The generated control tree is visited once before each wait. Only
     one record wakes up in a pass. Process its entire continuation,
     including any new starts, before selecting the next record. */
  uint32_t from = b->watches;
  Job x = task(b, v->args[0], depth+1);
  uint32_t middle = b->watches;
  if (b->failed) return out;
  if (v->op == OP_THEN) {
    when(b, x.result);
    Job y = task(b, apply_value(b->m, v->args[1], x.term), depth+1);
    set(b, out.result, y.result);
    end(b);
    out.term = y.term;
    out.instant = x.instant && y.instant;
  } else {
    Job y = task(b, v->args[1], depth+1);
    if (b->failed) return out;
    if (v->op == OP_BOTH) {
      when(b, x.result);
      when(b, y.result);
      uint32_t pair = cell(b, F_ZERO, 2);
      put(b, pair, 4, x.result);
      put(b, pair, 8, y.result);
      set(b, out.result, pair);
      end(b);
      end(b);
      out.term = val_make(b->m, OP_PAIR, 0, 2, x.term, y.term, NULL);
      out.instant = x.instant && y.instant;
    } else {
      /* A double completion in one pass is possible only at launch
         of two immediate points. Scheduled ties come from wait. */
      int right = x.instant && y.instant && earlier(b, x.term, y.term, 0) > 0;
      when(b, x.result);
      set(b, out.result, x.result);
      if (right) {
        when(b, y.result);
        set(b, out.result, y.result);
        end(b);
      }
      cancel(b, middle, b->watches);
      otherwise(b);
      when(b, y.result);
      set(b, out.result, y.result);
      cancel(b, from, middle);
      end(b);
      end(b);
      out.term = x.instant && y.instant && !b->failed ? (right ? y.term : x.term) : sym(b, out.result);
      out.instant = x.instant || y.instant;
    }
  }
  end(b);
  if (!out.term) residual(b);
  return out;
}

/* No body can execute twice. Reuse locals between mutually exclusive
   input lengths. A pass either finishes or consumes one record on the
   next iteration, so the last pass needs one extra iteration. */
static int specialize(Builder *b, const Value *body, uint32_t n) {
  Machine *m = b->m;
  Flow *f = b->f;
  b->next = F_RESERVED;
  b->watches = b->branches = b->arena = b->links = 0;
  b->dependency = 0;
  memset(b->carried, 0, sizeof b->carried);
  b->repeat = 1;
  uint32_t count = imm(b, n);
  when(b, ins(b, F_EQ, F_ARGC, count));
  const Value *args = val_make(m, OP_NIL, 0, 0, NULL, NULL, NULL);
  for (uint32_t i = n; args && i > 0; --i) {
    uint32_t arg = imm(b, FLOW_INPUT + 8u * (i - 1u));
    args = val_make(m, OP_CONS, 0, 2, sym(b, arg), args, NULL);
  }
  const Value *root = args ? apply_value(m, body, args) : NULL;
  emit(b, F_LOOP, local(b), f->budget.events + f->budget.prompts + 1u, 0, 0);
  Job job = task(b, root, 0);
  reject_if(b, F_READY);
  when(b, job.result);
  ret(b, job.result);
  end(b);
  emit(b, F_CALL_WAIT, F_READY, 0, 0, 0);
  reject_if(b, ins(b, F_GT, F_READY, imm(b, 0x8081)));
  emit(b, F_REPEAT, 0, F_READY, 0, 0);
  end(b);
  if (b->arena > f->arena) f->arena = b->arena;
  return !b->failed && !b->m->diag->set;
}

void flow_free(Flow *f) {
  if (!f) return;
  free(f->manifest);
  free(f->data);
  free(f->code);
  free(f);
}

int flow_compile(Machine *m, uint32_t index, const TaskBudget *budget, Flow **out) {
  if (out) *out = NULL;
  if (index >= m->def_count || !task_entry(m, m->defs[index].type) || !budget->wall_ms)
    return diag_fail(m->diag, "WASM_ENTRY", m->def, "select one checked Entry");
  m->def = m->defs[index].name;
  m->fuel = EVAL_FUEL_STEPS;
  if (budget->wall_ms > INT32_MAX)
    return diag_fail(m->diag, "WASM_DEADLINE", m->def, "W exceeds the supervised timer range");
  const Value *v = def_value(m, index);
  if (!val_is(v, OP_CTOR) || v->argc != 2)
    return diag_fail(m->diag, "WASM_ENTRY", m->def, "the entry must reduce to a point");
  Flow *f = calloc(1, sizeof *f);
  if (!f) return diag_fail(m->diag, "OOM", m->def, "no room for the workflow");
  f->budget = *budget;
  Builder b = {0};
  b.m = m;
  b.f = f;
  b.next = F_RESERVED;
  space(&b, FLOW_BASE);
  /* The only write through the zero base is the one-shot latch. */
  emit(&b, F_LOAD, F_ARGC, F_ZERO, 0, 0);
  when(&b, F_ARGC);
  emit(&b, F_CONST, F_HEAP, UINT32_MAX, 0, 0);
  ret(&b, F_HEAP);
  end(&b);
  emit(&b, F_CONST, F_HEAP, 1, 0, 0);
  put(&b, F_ZERO, 0, F_HEAP);
  emit(&b, F_LOAD, F_ARGC, F_ZERO, 4, 0);
  uint32_t init = f->count;
  emit(&b, F_CONST, F_HEAP, 0, 0, 0);
  if (budget->inputs > INPUT_COUNT_MAX || budget->input_bytes > TEXT_BYTES_MAX ||
      budget->prompts > TASK_PROMPTS_MAX || budget->events > 4096u * budget->prompts)
    reserve_error(&b);
  for (uint32_t n = 0; !b.failed && n <= budget->inputs; ++n)
    if (!specialize(&b, v->args[1], n)) b.failed = 1;
  ret(&b, imm(&b, (uint32_t)-2));
  if (!b.failed) {
    f->heap = align4(f->size + budget->inputs * budget->input_bytes);
    f->code[init].a = f->heap;
    if (f->heap > FLOW_BYTES || f->arena > FLOW_BYTES - f->heap) reserve_error(&b);
    f->pages = (f->heap + f->arena + 65535u) / 65536u;
    if (!verify_bounds(&b)) reserve_error(&b);
  }
  free(b.prefixes);
  int ok = !b.failed && !m->diag->set;
  if (ok && out) ok = flow_manifest(m, f);
  if (ok && out) *out = f;
  else flow_free(f);
  return ok;
}
