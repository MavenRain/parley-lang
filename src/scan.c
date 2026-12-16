/* Independent reader for the two Wasm subsets. Consume exactly the allowed
   sections and instructions for a verified program, including all label
   depths, scratch locals, guard operands, memargs and lengths. No other
   opcode is accepted. A byte inside an immediate is never an opcode. */
#include "target.h"
#include "flow.h"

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
   The workflow reader passes sign-extended i32 constants. */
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

/* Workflow ABI 1. This grammar checks the actual bytes, with no access
   to the emitter. Each alternative consumes exactly one verified step. */
static int value32(Reader *r, uint32_t word) {
  uint64_t signed_word = word < 2147483648u ? word : UINT64_MAX - (UINT32_MAX - word);
  return constant(r, 0x41, signed_word);
}

static int refusal(Reader *r) {
  return BYTES(r, 4, 64, 0x41, 0x7e, 0x0f, 11);
}

static int guarded(Reader *r, uint32_t bytes, uint32_t reg, uint32_t off, uint32_t width) {
  return off <= bytes && width <= bytes - off && get(r, reg) &&
         value32(r, bytes - off - width) && take(r, 0x4b) && refusal(r);
}

static int workflow_step(Reader *r, const FlowIns *i, uint32_t bytes) {
  uint32_t a = i->a, b = i->b, dest = i->dst;
  switch (i->op) {
  case F_CONST: return value32(r, a) && set(r, dest);
  case F_MOVE: return get(r, a) && set(r, dest);
  case F_ADD:
    return get(r, a) && BYTES(r, 0x41, 0x7f) && get(r, b) && BYTES(r, 0x6b, 0x4b) &&
           refusal(r) && get(r, a) && get(r, b) && take(r, 0x6a) && set(r, dest);
  case F_SUB:
    return get(r, a) && get(r, b) && take(r, 0x49) && refusal(r) &&
           get(r, a) && get(r, b) && take(r, 0x6b) && set(r, dest);
  case F_EQ: return get(r, a) && get(r, b) && take(r, 0x46) && set(r, dest);
  case F_NE: return get(r, a) && get(r, b) && take(r, 0x47) && set(r, dest);
  case F_GT: return get(r, a) && get(r, b) && take(r, 0x4b) && set(r, dest);
  case F_LT: return get(r, a) && get(r, b) && take(r, 0x49) && set(r, dest);
  case F_AND: return get(r, a) && get(r, b) && take(r, 0x71) && set(r, dest);
  case F_OR: return get(r, a) && get(r, b) && take(r, 0x72) && set(r, dest);
  case F_SHR: return get(r, a) && get(r, b) && take(r, 0x76) && set(r, dest);
  case F_LOAD:
    return guarded(r, bytes, a, b, 4) && get(r, a) &&
           BYTES(r, 0x28, 2) && count(r, b) && set(r, dest);
  case F_BYTE:
    return guarded(r, bytes, a, 0, 1) && get(r, a) && BYTES(r, 0x2d, 0, 0) && set(r, dest);
  case F_STORE:
    return guarded(r, bytes, a, b, 4) && get(r, a) && get(r, i->c) &&
           BYTES(r, 0x36, 2) && count(r, b);
  case F_NAT_EQ: case F_NAT_LE:
    return guarded(r, bytes, a, 0, 8) && guarded(r, bytes, b, 0, 8) &&
           get(r, a) && BYTES(r, 0x29, 3, 0) && get(r, b) && BYTES(r, 0x29, 3, 0) &&
           take(r, i->op == F_NAT_EQ ? 0x51 : 0x58) && set(r, dest);
  case F_IF: return get(r, a) && BYTES(r, 4, 64);
  case F_ELSE: return take(r, 5);
  case F_END: return take(r, 11);
  case F_LOOP:
    return value32(r, a) && set(r, dest) && BYTES(r, 3, 64) &&
           get(r, dest) && take(r, 0x45) && refusal(r) &&
           get(r, dest) && BYTES(r, 0x41, 1, 0x6b) && set(r, dest);
  case F_REPEAT: return get(r, a) && BYTES(r, 0x0d, 0, 11);
  case F_RETURN: return get(r, a) && take(r, 0x0f);
  case F_CALL_START:
    return value32(r, a) && BYTES(r, 0x41, 28) && get(r, b) && BYTES(r, 0x10, 0) && set(r, dest);
  case F_CALL_WAIT: return BYTES(r, 0x10, 1) && set(r, dest);
  case F_CALL_READ:
    return get(r, a) && get(r, b) && get(r, i->c) && BYTES(r, 0x10, 2) && set(r, dest);
  case F_CALL_CANCEL: return get(r, a) && BYTES(r, 0x10, 3) && set(r, dest);
  }
  return 0;
}

static int named(Reader *r, const char *name) {
  return count(r, strlen(name)) && text(r, name);
}

static int host(Reader *r, const char *name, unsigned type) {
  return named(r, "parley") && named(r, name) && index_op(r, 0, type);
}

int target_flow_scan(const Flow *f, const unsigned char *bytes, size_t n) {
  if (!bytes || !n || n > IR_MAX_MODULE || !flow_verified(f)) return 0;
  Reader file = {bytes, bytes+n}, s, run;
  if (!BYTES(&file, 0, 97, 115, 109, 1, 0, 0, 0) ||
      !section(&file, 0, &s) || !named(&s, "parley.workflow") ||
      !text(&s, f->manifest) || s.p != s.end ||
      !section(&file, 1, &s) ||
      !BYTES(&s, 3, 96, 3, 127, 127, 127, 1, 127, 96, 0, 1, 127, 96, 1, 127, 1, 127) ||
      s.p != s.end || !section(&file, 2, &s) || !count(&s, 4) ||
      !host(&s, "start", 0) || !host(&s, "wait", 1) ||
      !host(&s, "read", 0) || !host(&s, "cancel", 2) || s.p != s.end ||
      !section(&file, 3, &s) || !BYTES(&s, 1, 1) || s.p != s.end ||
      !section(&file, 5, &s) || !BYTES(&s, 1, 1) ||
      !count(&s, f->pages) || !count(&s, f->pages) || s.p != s.end ||
      !section(&file, 7, &s) || !count(&s, 2) || !named(&s, "memory") ||
      !BYTES(&s, 2, 0) || !named(&s, "run") || !BYTES(&s, 0, 4) || s.p != s.end ||
      !section(&file, 10, &s) || !count(&s, 1) || !sized(&s, &run) || s.p != s.end ||
      !count(&run, 1) || !count(&run, f->locals) || !take(&run, 127)) return 0;
  for (uint32_t j = 0; j < f->count; ++j)
    if (!workflow_step(&run, &f->code[j], f->pages * 65536u)) return 0;
  return BYTES(&run, 0x41, 0x7e, 11) && run.p == run.end &&
         section(&file, 11, &s) && file.p == file.end &&
         BYTES(&s, 1, 0) && value32(&s, FLOW_BASE) && take(&s, 11) &&
         count(&s, f->size - FLOW_BASE) && span(&s, f->data + FLOW_BASE, f->size - FLOW_BASE) &&
         s.p == s.end;
}
