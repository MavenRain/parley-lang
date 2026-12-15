/* Independent reader for the S2 Wasm subset. Consume exactly the allowed
   sections and instructions for a verified program, including all label
   depths, scratch locals, guard operands, memargs and lengths. No other
   opcode is accepted. A byte inside an immediate is never an opcode. */
#include "target.h"

#include <string.h>

typedef struct {
  const unsigned char *p, *end;
} Reader;

static int take(Reader *r, unsigned byte) {
  if (r->p == r->end || *r->p != byte) return 0;
  ++r->p;
  return 1;
}

static int span(Reader *r, const void *s, size_t n) {
  if (n > (size_t)(r->end - r->p) || memcmp(r->p, s, n)) return 0;
  r->p += n;
  return 1;
}

#define BYTES(r, ...) span(r, (const unsigned char[]){__VA_ARGS__}, sizeof((const unsigned char[]){__VA_ARGS__}))

/* Minimal unsigned LEB32 for lengths and indices. */
static int number(Reader *r, uint32_t *out) {
  uint32_t n = 0;
  for (unsigned shift = 0; shift <= 28; shift += 7) {
    unsigned b;
    if (r->p == r->end) return 0;
    b = *r->p++;
    if (shift == 28 && b >= 16) return 0;
    n |= (uint32_t)(b & 127u) << shift;
    if (b < 128) {
      *out = n;
      return shift == 0 || b != 0;
    }
  }
  return 0;
}

static int count(Reader *r, size_t expected) {
  uint32_t n;
  return number(r, &n) && n == expected;
}

static int index_op(Reader *r, unsigned op, size_t index) {
  return take(r, op) && count(r, index);
}

static int sized(Reader *r, Reader *sub) {
  uint32_t n;
  if (!number(r, &n) || n > (size_t)(r->end - r->p)) return 0;
  sub->p = r->p;
  r->p += n;
  sub->end = r->p;
  return 1;
}

static int section(Reader *r, unsigned id, Reader *sub) {
  return take(r, id) && sized(r, sub);
}

/* A constant must use the signed encoding of exactly this bit pattern.
   All i32 constants in our subset are small nonnegative table sizes. */
static int constant(Reader *r, unsigned op, uint64_t expected) {
  uint64_t n = 0;
  unsigned last = 0;
  if (!take(r, op)) return 0;
  for (unsigned shift = 0; shift <= 63; shift += 7) {
    unsigned b;
    if (r->p == r->end) return 0;
    b = *r->p++;
    if (shift == 63 && b != 0 && b != 127) return 0;
    n |= (uint64_t)(b & 127u) << shift;
    if (b < 128) {
      if (shift && ((b == 0 && !(last & 64)) || (b == 127 && (last & 64)))) return 0;
      if (shift < 63 && (b & 64)) n |= UINT64_MAX << (shift + 7u);
      return n == expected;
    }
    last = b;
  }
  return 0;
}

static int get(Reader *r, uint32_t i) { return index_op(r, 0x20, i); }
static int set(Reader *r, uint32_t i) { return index_op(r, 0x21, i); }
static int lit(Reader *r, uint64_t n) { return constant(r, 0x42, n); }

/* select(1,d,d==0) directly precedes every div_u and rem_u. No other
   division, signed conversion, or fallible numeric instruction exists. */
static int divisor(Reader *r, uint32_t d) {
  return lit(r, 1) && get(r, d) && get(r, d) && BYTES(r, 0x50, 0x1b);
}

static int operation(Reader *r, IrOp op, uint32_t a) {
  uint32_t b = a + 1u;
  switch (op) {
  case IR_OP_ADD: return take(r, 0x7c);
  case IR_OP_MUL: return take(r, 0x7e);
  case IR_OP_OR: return take(r, 0x84);
  case IR_OP_EQ: return BYTES(r, 0x51, 0xad);
  case IR_OP_LE: return BYTES(r, 0x58, 0xad);
  case IR_OP_SUB:
    return set(r, b) && set(r, a) && get(r, a) && get(r, b) &&
           get(r, a) && get(r, b) && BYTES(r, 0x5a, 0x1b) && get(r, b) && take(r, 0x7d);
  case IR_OP_ADD_CARRY:
    return set(r, b) && set(r, a) && get(r, a) && lit(r, UINT64_MAX) &&
           get(r, b) && BYTES(r, 0x7d, 0x56, 0xad);
  case IR_OP_MUL_CARRY:
    return set(r, b) && set(r, a) && get(r, b) && lit(r, UINT64_MAX) &&
           divisor(r, a) && BYTES(r, 0x80, 0x56, 0xad);
  case IR_OP_DIV:
  case IR_OP_MOD:
    return set(r, b) && set(r, a) && get(r, a) && divisor(r, b) &&
           take(r, op == IR_OP_DIV ? 0x80 : 0x82);
  }
  return 0;
}

static int expr(Reader *r, const IrExpr *e, uint32_t t) {
  switch (e->kind) {
  case IR_EXPR_CONST: return lit(r, e->value);
  case IR_EXPR_LOCAL: return get(r, e->local);
  case IR_EXPR_BINARY:
    return expr(r, e->left, t) && expr(r, e->right, t) && operation(r, e->op, t);
  case IR_EXPR_PROOF:
    return e->op == IR_OP_EQ ? expr(r, e->left, t) : lit(r, 0);
  case IR_EXPR_LOAD:
    return expr(r, e->left, t) && BYTES(r, 0xa7, 0x29, 3) && count(r, 8u * e->field);
  }
  return 0;
}

static int block(Reader *r, const IrBlock *b, uint32_t t);

static int table(Reader *r, const IrStmt *s, uint32_t t) {
  size_t n = s->arm_count;
  for (size_t i = 0; i <= n; i++) if (!BYTES(r, 2, 0x40)) return 0;
  if (!expr(r, s->expr, t) || !index_op(r, 0x22, t) || !take(r, 0xa7) ||
      !constant(r, 0x41, n) || !get(r, t) || !lit(r, n) ||
      !BYTES(r, 0x54, 0x1b, 0x0e) || !count(r, n)) return 0;
  for (size_t i = 0; i < n; i++) if (!count(r, i)) return 0;
  if (!count(r, n)) return 0; /* The default must target the outer block. */
  for (size_t i = 0; i < n; i++)
    if (!take(r, 11) || !block(r, s->arms + i, t) || !index_op(r, 12, n - 1u - i)) return 0;
  return take(r, 11);
}

static int statement(Reader *r, const IrStmt *s, uint32_t t) {
  switch (s->kind) {
  case IR_STMT_SET: return expr(r, s->expr, t) && set(r, s->local);
  case IR_STMT_ALLOC:
    if (!BYTES(r, 0x23, 0) || !index_op(r, 0x22, t + 2u) ||
        !lit(r, 8u * s->field_count) || !BYTES(r, 0x7c, 0x24, 0)) return 0;
    for (size_t i = 0; i < s->field_count; i++)
      if (!get(r, t + 2u) || !take(r, 0xa7) || !expr(r, s->fields[i], t) ||
          !BYTES(r, 0x37, 3) || !count(r, i * 8u)) return 0;
    return get(r, t + 2u) && set(r, s->local);
  case IR_STMT_IF:
    return expr(r, s->expr, t) && BYTES(r, 0x50, 4, 0x40) &&
           block(r, &s->otherwise, t) && take(r, 5) && block(r, &s->body, t) && take(r, 11);
  case IR_STMT_SWITCH:
    return table(r, s, t);
  case IR_STMT_WHILE:
  case IR_STMT_REPEAT:
    return expr(r, s->expr, t) && set(r, s->counter) && BYTES(r, 2, 0x40, 3, 0x40) &&
           get(r, s->counter) && BYTES(r, 0x50, 13, 1) &&
           (s->kind != IR_STMT_WHILE || (get(r, s->local) && BYTES(r, 0x50, 13, 1))) &&
           block(r, &s->body, t) && get(r, s->counter) && lit(r, 1) && take(r, 0x7d) &&
           set(r, s->counter) && BYTES(r, 12, 0, 11, 11);
  case IR_STMT_RETURN:
    return (!s->present || expr(r, s->present, t)) && expr(r, s->expr, t);
  case IR_STMT_TRAP: return 0;
  }
  return 0;
}

static int block(Reader *r, const IrBlock *b, uint32_t t) {
  for (size_t i = 0; i < b->count; i++) if (!statement(r, b->items[i], t)) return 0;
  return 1;
}

static int entry(Reader *r, const IrFunc *fn) {
  Reader body;
  if (!sized(r, &body) || !count(&body, 1) ||
      !count(&body, fn->local_count + 3u - fn->param_count) ||
      !BYTES(&body, 0x7e, 0x42, 0, 0x24, 0)) return 0;
  for (uint32_t k = 0; k < fn->param_count; k++) {
    if (!fn->bounds[k]) continue;
    if (!get(&body, k) || !lit(&body, fn->bounds[k]) || !BYTES(&body, 0x5a, 4, 0x40) ||
        !lit(&body, 0) || (fn->optional && !lit(&body, 0)) || !BYTES(&body, 15, 11)) return 0;
  }
  return block(&body, &fn->body, fn->local_count) && take(&body, 11) && body.p == body.end;
}

static int text(Reader *r, const char *s) { return span(r, s, strlen(s)); }

/* Match names and parameter bounds outside the code section too. */
static int abi(Reader *r, const IrProgram *prog) {
  if (!count(r, 10) || !text(r, "parley.abi")) return 0;
  for (size_t i = 0; i < prog->func_count; i++) {
    const IrFunc *fn = prog->funcs + i;
    if (!text(r, fn->name) || !take(r, ' ') || (fn->optional && !text(r, "option-")) ||
        !text(r, fn->result == IR_SCALAR_NAT ? "nat" : "flag")) return 0;
    for (size_t j = 0; j < fn->param_count; j++) {
      if (fn->params[j] == IR_SCALAR_FLAG) {
        if (!text(r, " flag")) return 0;
      } else if (!fn->bounds[j]) {
        if (!text(r, " nat")) return 0;
      } else {
        char digits[20];
        uint64_t n = fn->bounds[j];
        unsigned k = 0;
        if (!text(r, " fin")) return 0;
        while (n) {
          digits[k++] = (char)('0' + n % 10u);
          n /= 10u;
        }
        while (k) if (!take(r, digits[--k])) return 0;
      }
    }
    if (!take(r, '\n')) return 0;
  }
  return r->p == r->end;
}

/* Exact section order excludes imports, tables, start, data and extensions.
   There is one private memory of one page and one mutable i64 cursor. */
static int module(Reader *r, const IrProgram *prog) {
  Reader data, types, funcs, memory, globals, exports, code;
  size_t n = prog->func_count;
  if (!BYTES(r, 0, 0x61, 0x73, 0x6d, 1, 0, 0, 0) ||
      !section(r, 0, &data) || !abi(&data, prog) ||
      !section(r, 1, &types) || !count(&types, n) ||
      !section(r, 3, &funcs) || !count(&funcs, n) ||
      !section(r, 5, &memory) || !BYTES(&memory, 1, 1, 1, 1) || memory.p != memory.end ||
      !section(r, 6, &globals) || !BYTES(&globals, 1, 0x7e, 1, 0x42, 0, 11) ||
      globals.p != globals.end || !section(r, 7, &exports) || !count(&exports, n) ||
      !section(r, 10, &code) || !count(&code, n) || r->p != r->end) return 0;
  for (size_t i = 0; i < n; i++) {
    const IrFunc *fn = prog->funcs + i;
    if (!take(&types, 0x60) || !count(&types, fn->param_count)) return 0;
    for (size_t k = 0; k < fn->param_count; k++) if (!take(&types, 0x7e)) return 0;
    if (!count(&types, 1u + fn->optional) || !take(&types, 0x7e) ||
        (fn->optional && !take(&types, 0x7e)) || !count(&funcs, i) ||
        !count(&exports, strlen(fn->name)) || !text(&exports, fn->name) ||
        !index_op(&exports, 0, i) || !entry(&code, fn)) return 0;
  }
  return types.p == types.end && funcs.p == funcs.end && exports.p == exports.end && code.p == code.end;
}

int target_scan(const IrProgram *prog, const unsigned char *bytes, size_t n, FILE *err) {
  Reader r;
  IrBudget max;
  if (!prog || !bytes || n > IR_MAX_MODULE || IR_WORDS != 8192u ||
      (prog->func_count && !prog->funcs)) return 0;
  for (size_t i = 0; i < prog->func_count; i++) {
    if (ir_verify(prog->funcs + i, &max)) return 0;
    for (size_t j = 0; j < i; j++)
      if (!strcmp(prog->funcs[i].name, prog->funcs[j].name)) return 0;
  }
  r.p = bytes;
  r.end = bytes + n;
  if (module(&r, prog)) return 1;
  if (err) fputs("langc: WASM_SCAN: module differs from verified IR\n", err);
  return 0;
}
