/* The kit's direct Wasm writer with a fixed one-page heap. Each entry has
   one i64 result or a pair of i64 results (presence, payload). There are
   no calls. Memory and the bump pointer are private to the instance.

   Each entry has three i64 scratch locals after the IR locals: S and S + 1
   hold the operands of SUB, ADD_CARRY and MUL_CARRY, and S + 2 holds the
   address of an ALLOC. An operator reads its operands into S and S + 1 only
   after both operand expressions are done, so a nested operator cannot
   overwrite them.

   Each sized part (a section, a function body) is written in two passes: the
   first pass counts the bytes, the second pass writes them after the size.
   The complete binary must pass the independent reader before output. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "target.h"
#include "flow.h"

#define WASM_DEPTH_MAX (IR_MAX_STACK * 3u)

enum {
  OP_BLOCK = 0x02,
  OP_LOOP = 0x03,
  OP_IF = 0x04,
  OP_ELSE = 0x05,
  OP_END = 0x0B,
  OP_BR = 0x0C,
  OP_BR_IF = 0x0D,
  OP_BR_TABLE = 0x0E,
  OP_RETURN = 0x0F,
  OP_SELECT = 0x1B,
  OP_LOCAL_GET = 0x20,
  OP_LOCAL_SET = 0x21,
  OP_LOCAL_TEE = 0x22,
  OP_GLOBAL_GET = 0x23,
  OP_GLOBAL_SET = 0x24,
  OP_I64_LOAD = 0x29,
  OP_I64_STORE = 0x37,
  OP_I32_CONST = 0x41,
  OP_I64_CONST = 0x42,
  OP_I64_EQZ = 0x50,
  OP_I64_EQ = 0x51,
  OP_I64_LT_U = 0x54,
  OP_I64_GT_U = 0x56,
  OP_I64_LE_U = 0x58,
  OP_I64_GE_U = 0x5A,
  OP_I64_ADD = 0x7C,
  OP_I64_SUB = 0x7D,
  OP_I64_MUL = 0x7E,
  OP_I64_DIV_U = 0x80,
  OP_I64_REM_U = 0x82,
  OP_I64_OR = 0x84,
  OP_I32_WRAP_I64 = 0xA7,
  OP_I64_EXTEND_I32_U = 0xAD,
  TYPE_I64 = 0x7E,
  TYPE_FUNC = 0x60,
  TYPE_EMPTY = 0x40,
  ALIGN_WORD = 3
};

enum {
  SECTION_TYPE = 1,
  SECTION_FUNCTION = 3,
  SECTION_MEMORY = 5,
  SECTION_GLOBAL = 6,
  SECTION_EXPORT = 7,
  SECTION_CODE = 10
};

/* A byte sink. With data == NULL it only counts. */
typedef struct {
  unsigned char *data;
  size_t count;
  FILE *err;
  size_t capacity;
} Sink;

typedef int (*Part)(Sink *s, const void *arg);

const char target_name[] = "wasm";

static int put_byte(Sink *s, unsigned v) {
  if (s->count >= IR_MAX_MODULE || (s->data && s->count >= s->capacity)) return 0;
  if (s->data) s->data[s->count] = (unsigned char)v;
  s->count++;
  return 1;
}

static int put_uleb(Sink *s, uint64_t v) {
  int ok = 1;
  for (; ok && v >= 0x80u; v >>= 7) ok = put_byte(s, (unsigned)(v & 0x7Fu) | 0x80u);
  return ok && put_byte(s, (unsigned)v);
}

/* Signed LEB128 of the two's complement value of V. */
static int put_sleb(Sink *s, uint64_t v) {
  uint64_t fill = (v >> 63) != 0 ? ~(~(uint64_t)0 >> 7) : 0;
  unsigned low = (unsigned)(v & 0x7Fu);
  uint64_t rest = (v >> 7) | fill;
  int last = (rest == 0 && (low & 0x40u) == 0) || (rest == ~(uint64_t)0 && (low & 0x40u) != 0);
  int ok = put_byte(s, last ? low : low | 0x80u);
  return ok && (last || put_sleb(s, rest));
}

static int put_name(Sink *s, const char *name) {
  size_t i;
  size_t len = strlen(name);
  int ok = put_uleb(s, len);
  for (i = 0; i < len && ok; i++) ok = put_byte(s, (unsigned char)name[i]);
  return ok;
}

/* Writes the byte size of PART, then PART. */
static int sized(Sink *s, Part part, const void *arg) {
  Sink count = {NULL, 0, s->err, 0};
  return part(&count, arg) && put_uleb(s, count.count) && part(s, arg);
}

static int section(Sink *s, unsigned id, Part part, const void *arg) {
  return put_byte(s, id) && sized(s, part, arg);
}

static int op2(Sink *s, unsigned op, uint64_t imm) {
  return put_byte(s, op) && put_uleb(s, imm);
}

static int i64_const(Sink *s, uint64_t v) {
  return put_byte(s, OP_I64_CONST) && put_sleb(s, v);
}

static int i32_const(Sink *s, uint64_t v) {
  return put_byte(s, OP_I32_CONST) && put_sleb(s, v);
}

static int memarg(Sink *s, unsigned op, uint32_t word) {
  return put_byte(s, op) && put_uleb(s, ALIGN_WORD) && put_uleb(s, 8u * (uint64_t)word);
}

static int deep(Sink *s) {
  fprintf(s->err, "langc: WASM_DEPTH: -: the IR nests deeper than %u levels\n", WASM_DEPTH_MAX);
  return 0;
}

static int emit_expr(Sink *s, const IrExpr *e, uint32_t t, unsigned depth);

/* The operands are on the stack. Moves them to the scratch locals T, T + 1. */
static int operands(Sink *s, uint32_t t) {
  return op2(s, OP_LOCAL_SET, t + 1u) && op2(s, OP_LOCAL_SET, t);
}

static int emit_op(Sink *s, IrOp op, uint32_t t) {
  switch (op) {
    case IR_OP_ADD:
      return put_byte(s, OP_I64_ADD);
    case IR_OP_SUB: /* select(a, b, a >= b) - b */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t + 1u) &&
             op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_GE_U) &&
             put_byte(s, OP_SELECT) && op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_SUB);
    case IR_OP_MUL:
      return put_byte(s, OP_I64_MUL);
    case IR_OP_DIV:
    case IR_OP_MOD:
      /* The proof establishes b > 0. Also guard the actual divisor. */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t) && i64_const(s, 1) &&
             op2(s, OP_LOCAL_GET, t + 1u) && op2(s, OP_LOCAL_GET, t + 1u) &&
             put_byte(s, OP_I64_EQZ) && put_byte(s, OP_SELECT) &&
             put_byte(s, op == IR_OP_DIV ? OP_I64_DIV_U : OP_I64_REM_U);
    case IR_OP_EQ:
      return put_byte(s, OP_I64_EQ) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_LE:
      return put_byte(s, OP_I64_LE_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_ADD_CARRY: /* a > MAX - b */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t) && i64_const(s, UINT64_MAX) &&
             op2(s, OP_LOCAL_GET, t + 1u) && put_byte(s, OP_I64_SUB) &&
             put_byte(s, OP_I64_GT_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_MUL_CARRY:
      /* Exact: a * b > 2^64 - 1 if and only if b > floor((2^64 - 1) / a), for
         a > 0. For a = 0 the divisor is 1, and no b is larger than 2^64 - 1. */
      return operands(s, t) && op2(s, OP_LOCAL_GET, t + 1u) && i64_const(s, ~(uint64_t)0) && i64_const(s, 1) &&
             op2(s, OP_LOCAL_GET, t) && op2(s, OP_LOCAL_GET, t) && put_byte(s, OP_I64_EQZ) && put_byte(s, OP_SELECT) &&
             put_byte(s, OP_I64_DIV_U) && put_byte(s, OP_I64_GT_U) && put_byte(s, OP_I64_EXTEND_I32_U);
    case IR_OP_OR:
      return put_byte(s, OP_I64_OR);
  }
  return 0;
}

static int emit_expr(Sink *s, const IrExpr *e, uint32_t t, unsigned depth) {
  if (depth > WASM_DEPTH_MAX) return deep(s);
  switch (e->kind) {
    case IR_EXPR_CONST:
      return i64_const(s, e->value);
    case IR_EXPR_LOCAL:
      return op2(s, OP_LOCAL_GET, e->local);
    case IR_EXPR_PROOF:
      return e->op == IR_OP_EQ ? emit_expr(s, e->left, t, depth + 1u) : i64_const(s, 0);
    case IR_EXPR_BINARY:
      return emit_expr(s, e->left, t, depth + 1u) && emit_expr(s, e->right, t, depth + 1u) && emit_op(s, e->op, t);
    case IR_EXPR_LOAD:
      return emit_expr(s, e->left, t, depth + 1u) && put_byte(s, OP_I32_WRAP_I64) && memarg(s, OP_I64_LOAD, e->field);
  }
  return 0;
}

static int emit_block(Sink *s, const IrBlock *b, uint32_t t, unsigned depth);

/* local := alloc(8 * n); word k := fields[k]. The address waits in T + 2. */
static int emit_alloc(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  size_t k;
  int ok = op2(s, OP_GLOBAL_GET, 0) && op2(s, OP_LOCAL_TEE, t + 2u) &&
           i64_const(s, 8u * st->field_count) && put_byte(s, OP_I64_ADD) && op2(s, OP_GLOBAL_SET, 0);
  for (k = 0; k < st->field_count && ok; k++) {
    ok = op2(s, OP_LOCAL_GET, t + 2u) && put_byte(s, OP_I32_WRAP_I64) && emit_expr(s, st->fields[k], t, depth + 1u) &&
         memarg(s, OP_I64_STORE, (uint32_t)k);
  }
  return ok && op2(s, OP_LOCAL_GET, t + 2u) && op2(s, OP_LOCAL_SET, st->local);
}

/* The index proof makes the default unreachable. The full i64 comparison
   precedes selection of the i32 index. Label n exits the whole switch. */
static int emit_switch(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  size_t k;
  size_t n = st->arm_count;
  int ok = put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY);
  for (k = 0; k < n && ok; k++) ok = put_byte(s, OP_BLOCK) && put_byte(s, TYPE_EMPTY);
  ok = ok && emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_TEE, t) && put_byte(s, OP_I32_WRAP_I64) &&
       i32_const(s, n) && op2(s, OP_LOCAL_GET, t) && i64_const(s, n) && put_byte(s, OP_I64_LT_U) &&
       put_byte(s, OP_SELECT) && op2(s, OP_BR_TABLE, n);
  for (k = 0; k <= n && ok; k++) ok = put_uleb(s, k);
  for (k = 0; k < n && ok; k++) {
    ok = put_byte(s, OP_END) && emit_block(s, &st->arms[k], t, depth + 1u) && op2(s, OP_BR, n - k - 1u);
  }
  return ok && put_byte(s, OP_END);
}

/* counter := expr; then, at the top of each run, leave when counter = 0 or
   (for WHILE) local = 0. counter decreases by 1 after each run. */
static int emit_loop(Sink *s, const IrStmt *st, int is_while, uint32_t t, unsigned depth) {
  return emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_SET, st->counter) && put_byte(s, OP_BLOCK) &&
         put_byte(s, TYPE_EMPTY) && put_byte(s, OP_LOOP) && put_byte(s, TYPE_EMPTY) &&
         op2(s, OP_LOCAL_GET, st->counter) && put_byte(s, OP_I64_EQZ) && op2(s, OP_BR_IF, 1) &&
         (!is_while || (op2(s, OP_LOCAL_GET, st->local) && put_byte(s, OP_I64_EQZ) && op2(s, OP_BR_IF, 1))) &&
         emit_block(s, &st->body, t, depth + 1u) && op2(s, OP_LOCAL_GET, st->counter) && i64_const(s, 1) &&
         put_byte(s, OP_I64_SUB) && op2(s, OP_LOCAL_SET, st->counter) && op2(s, OP_BR, 0) && put_byte(s, OP_END) &&
         put_byte(s, OP_END);
}

static int emit_stmt(Sink *s, const IrStmt *st, uint32_t t, unsigned depth) {
  if (depth > WASM_DEPTH_MAX) return deep(s);
  switch (st->kind) {
    case IR_STMT_SET:
      return emit_expr(s, st->expr, t, depth + 1u) && op2(s, OP_LOCAL_SET, st->local);
    case IR_STMT_ALLOC:
      return emit_alloc(s, st, t, depth);
    case IR_STMT_IF: /* expr = 0: otherwise, else: body */
      return emit_expr(s, st->expr, t, depth + 1u) && put_byte(s, OP_I64_EQZ) && put_byte(s, OP_IF) &&
             put_byte(s, TYPE_EMPTY) && emit_block(s, &st->otherwise, t, depth + 1u) && put_byte(s, OP_ELSE) &&
             emit_block(s, &st->body, t, depth + 1u) && put_byte(s, OP_END);
    case IR_STMT_SWITCH:
      return emit_switch(s, st, t, depth);
    case IR_STMT_REPEAT:
      return emit_loop(s, st, 0, t, depth);
    case IR_STMT_WHILE:
      return emit_loop(s, st, 1, t, depth);
    case IR_STMT_TRAP:
      return 0;
    case IR_STMT_RETURN:
      return (!st->present || emit_expr(s, st->present, t, depth + 1u)) &&
             emit_expr(s, st->expr, t, depth + 1u);
  }
  return 0;
}

static int emit_block(Sink *s, const IrBlock *b, uint32_t t, unsigned depth) {
  size_t i;
  int ok = depth <= WASM_DEPTH_MAX || deep(s);
  for (i = 0; i < b->count && ok; i++) ok = emit_stmt(s, b->items[i], t, depth + 1u);
  return ok;
}

static int part_entry(Sink *s, const void *arg) {
  const IrFunc *fn = arg;
  uint32_t t = fn->local_count;
  size_t k;
  int ok = put_uleb(s, 1) && put_uleb(s, (uint64_t)(fn->local_count - fn->param_count) + 3u) &&
           put_byte(s, TYPE_I64) && i64_const(s, 0) && op2(s, OP_GLOBAL_SET, 0);
  /* Even a raw call outside the typed host ABI cannot reach a loop with
     an unproved count. The host reports an invalid input before a call. */
  for (k = 0; k < fn->param_count && ok; k++) {
    if (!fn->bounds[k]) continue;
    ok = op2(s, OP_LOCAL_GET, k) && i64_const(s, fn->bounds[k]) && put_byte(s, OP_I64_GE_U) &&
         put_byte(s, OP_IF) && put_byte(s, TYPE_EMPTY) && i64_const(s, 0) &&
         (!fn->optional || i64_const(s, 0)) && put_byte(s, OP_RETURN) && put_byte(s, OP_END);
  }
  return ok && emit_block(s, &fn->body, t, 0) && put_byte(s, OP_END);
}

static int part_types(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  size_t k;
  int ok = put_uleb(s, prog->func_count);
  for (i = 0; i < prog->func_count && ok; i++) {
    ok = put_byte(s, TYPE_FUNC) && put_uleb(s, prog->funcs[i].param_count);
    for (k = 0; k < prog->funcs[i].param_count && ok; k++) ok = put_byte(s, TYPE_I64);
    ok = ok && put_uleb(s, prog->funcs[i].optional ? 2 : 1) && put_byte(s, TYPE_I64) &&
         (!prog->funcs[i].optional || put_byte(s, TYPE_I64));
  }
  return ok;
}

static int part_functions(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  int ok = put_uleb(s, prog->func_count);
  for (i = 0; i < prog->func_count && ok; i++) ok = put_uleb(s, i);
  return ok;
}

static int part_memory(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 1) && put_byte(s, 1) && put_uleb(s, 1) && put_uleb(s, 1);
}

static int part_global(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 1) && put_byte(s, TYPE_I64) && put_byte(s, 1) && i64_const(s, 0) && put_byte(s, OP_END);
}

static int part_exports(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  int ok = put_uleb(s, prog->func_count);
  for (i = 0; i < prog->func_count && ok; i++) {
    ok = put_name(s, prog->funcs[i].name) && put_byte(s, 0) && put_uleb(s, i);
  }
  return ok;
}

static int part_code(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  size_t i;
  int ok = put_uleb(s, prog->func_count);
  for (i = 0; i < prog->func_count && ok; i++) ok = sized(s, part_entry, &prog->funcs[i]);
  return ok;
}

static int ascii(Sink *s, const char *text) {
  while (*text) if (!put_byte(s, (unsigned char)*text++)) return 0;
  return 1;
}

static int signature(Sink *s, const IrFunc *fn) {
  char param[32];
  if (!ascii(s, fn->name) || !ascii(s, fn->optional ? " option-" : " ") ||
      !ascii(s, fn->result == IR_SCALAR_FLAG ? "flag" : "nat")) return 0;
  for (size_t k = 0; k < fn->param_count; k++) {
    const char *type = " nat";
    if (fn->params[k] == IR_SCALAR_FLAG) type = " flag";
    else if (fn->bounds[k]) {
      snprintf(param, sizeof param, " fin%llu", (unsigned long long)fn->bounds[k]);
      type = param;
    }
    if (!ascii(s, type)) return 0;
  }
  return put_byte(s, '\n');
}

static int part_abi(Sink *s, const void *arg) {
  const IrProgram *prog = arg;
  if (!put_name(s, "parley.abi")) return 0;
  for (size_t i = 0; i < prog->func_count; i++)
    if (!signature(s, &prog->funcs[i])) return 0;
  return 1;
}

int target_abi_line(const IrFunc *fn, FILE *out, FILE *err) {
  Sink s = {NULL, 0, err, 0};
  int ok;
  if (!signature(&s, fn)) return 0;
  s.capacity = s.count;
  s.data = malloc(s.capacity);
  s.count = 0;
  ok = s.data && signature(&s, fn) && fwrite(s.data, 1, s.count, out) == s.count;
  free(s.data);
  return ok;
}

/* Workflow ABI 1. Keep the kit's bounded two-pass sink. Use one flat
   function and a fixed memory. Only the four imports can be called. */
static int get32(Sink *s, uint32_t reg) {
  return op2(s, OP_LOCAL_GET, reg);
}

static int set32(Sink *s, uint32_t reg) {
  return op2(s, OP_LOCAL_SET, reg);
}

static int word32(Sink *s, uint32_t n) {
  uint64_t bits = n;
  if (n & 0x80000000u) bits |= UINT64_C(0xffffffff00000000);
  return i32_const(s, bits);
}

/* A false host assumption returns a boundary error. Even on corruption
   there is no need for a trap, unchecked offset sum or wrapped cursor. */
static int fail_if(Sink *s) {
  return op2(s, OP_IF, TYPE_EMPTY) && word32(s, (uint32_t)-2) &&
         put_byte(s, OP_RETURN) && put_byte(s, OP_END);
}

static int address(Sink *s, uint32_t memory, uint32_t reg, uint32_t need) {
  return memory >= need && get32(s, reg) && word32(s, memory - need) &&
         put_byte(s, 0x4b) && fail_if(s);
}

static int emit_step(Sink *s, const FlowIns *i, uint32_t memory) {
  uint32_t a = i->a, b = i->b, d = i->dst;
  unsigned op;
  switch (i->op) {
  case F_CONST: return word32(s, a) && set32(s, d);
  case F_MOVE: return get32(s, a) && set32(s, d);
  case F_ADD:
    if (!get32(s, a) || !word32(s, UINT32_MAX) || !get32(s, b) ||
        !put_byte(s, 0x6b) || !put_byte(s, 0x4b) || !fail_if(s)) return 0;
    op = 0x6a;
    break;
  case F_SUB:
    if (!get32(s, a) || !get32(s, b) || !put_byte(s, 0x49) || !fail_if(s)) return 0;
    op = 0x6b;
    break;
  case F_EQ:  op = 0x46; break;
  case F_NE:  op = 0x47; break;
  case F_LT:  op = 0x49; break;
  case F_GT:  op = 0x4b; break;
  case F_AND: op = 0x71; break;
  case F_OR:  op = 0x72; break;
  case F_SHR: op = 0x76; break;
  case F_LOAD:
    return address(s, memory, a, b+4) && get32(s, a) &&
           op2(s, 0x28, 2) && put_uleb(s, b) && set32(s, d);
  case F_BYTE:
    return address(s, memory, a, 1) && get32(s, a) &&
           op2(s, 0x2d, 0) && put_byte(s, 0) && set32(s, d);
  case F_STORE:
    return address(s, memory, a, b+4) && get32(s, a) && get32(s, i->c) &&
           op2(s, 0x36, 2) && put_uleb(s, b);
  case F_NAT_EQ: case F_NAT_LE:
    return address(s, memory, a, 8) && address(s, memory, b, 8) &&
           get32(s, a) && memarg(s, OP_I64_LOAD, 0) &&
           get32(s, b) && memarg(s, OP_I64_LOAD, 0) &&
           put_byte(s, i->op == F_NAT_EQ ? OP_I64_EQ : OP_I64_LE_U) && set32(s, d);
  case F_IF: return get32(s, a) && op2(s, OP_IF, TYPE_EMPTY);
  case F_ELSE: return put_byte(s, OP_ELSE);
  case F_END: return put_byte(s, OP_END);
  case F_LOOP:
    return word32(s, a) && set32(s, d) && op2(s, OP_LOOP, TYPE_EMPTY) &&
           get32(s, d) && put_byte(s, 0x45) && fail_if(s) && get32(s, d) &&
           word32(s, 1) && put_byte(s, 0x6b) && set32(s, d);
  case F_REPEAT:
    return get32(s, a) && op2(s, OP_BR_IF, 0) && put_byte(s, OP_END);
  case F_RETURN: return get32(s, a) && put_byte(s, OP_RETURN);
  case F_CALL_START:
    return word32(s, a) && word32(s, FLOW_DESC) && get32(s, b) &&
           op2(s, 0x10, F_START) && set32(s, d);
  case F_CALL_WAIT: return op2(s, 0x10, F_WAIT) && set32(s, d);
  case F_CALL_READ:
    return get32(s, a) && get32(s, b) && get32(s, i->c) &&
           op2(s, 0x10, F_READ) && set32(s, d);
  case F_CALL_CANCEL: return get32(s, a) && op2(s, 0x10, F_CANCEL) && set32(s, d);
  default: return 0;
  }
  return get32(s, a) && get32(s, b) && put_byte(s, op) && set32(s, d);
}

static int flow_types(Sink *s, const void *arg) {
  const unsigned arity[] = {3, 0, 1};
  (void)arg;
  if (!put_uleb(s, 3)) return 0;
  for (unsigned i = 0; i < 3; ++i) {
    if (!op2(s, TYPE_FUNC, arity[i])) return 0;
    for (unsigned j = 0; j < arity[i]; ++j)
      if (!put_byte(s, 0x7f)) return 0;
    if (!put_uleb(s, 1) || !put_byte(s, 0x7f)) return 0;
  }
  return 1;
}

static int flow_imports(Sink *s, const void *arg) {
  const char *names[] = {"start", "wait", "read", "cancel"};
  const unsigned types[] = {0, 1, 0, 2};
  (void)arg;
  if (!put_uleb(s, F_IMPORTS)) return 0;
  for (unsigned i = 0; i < F_IMPORTS; ++i)
    if (!put_name(s, "parley") || !put_name(s, names[i]) || !op2(s, 0, types[i])) return 0;
  return 1;
}

static int flow_function(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 1) && put_uleb(s, 1);
}

static int flow_memory(Sink *s, const void *arg) {
  const Flow *f = arg;
  return put_uleb(s, 1) && put_byte(s, 1) && put_uleb(s, f->pages) && put_uleb(s, f->pages);
}

static int flow_exports(Sink *s, const void *arg) {
  (void)arg;
  return put_uleb(s, 2) && put_name(s, "memory") && op2(s, 2, 0) &&
         put_name(s, "run") && op2(s, 0, F_IMPORTS);
}

static int flow_body(Sink *s, const void *arg) {
  const Flow *f = arg;
  if (!put_uleb(s, 1) || !put_uleb(s, f->locals) || !put_byte(s, 0x7f)) return 0;
  for (uint32_t j = 0; j < f->count; ++j)
    if (!emit_step(s, f->code+j, f->pages * 65536u)) return 0;
  return word32(s, (uint32_t)-2) && put_byte(s, OP_END);
}

static int flow_code(Sink *s, const void *arg) {
  return put_uleb(s, 1) && sized(s, flow_body, arg);
}

static int flow_data(Sink *s, const void *arg) {
  const Flow *f = arg;
  if (!put_uleb(s, 1) || !put_uleb(s, 0) || !word32(s, FLOW_BASE) ||
      !put_byte(s, OP_END) || !put_uleb(s, f->size - FLOW_BASE)) return 0;
  for (uint32_t j = FLOW_BASE; j < f->size; ++j)
    if (!put_byte(s, f->data[j])) return 0;
  return 1;
}

static int flow_contract(Sink *s, const void *arg) {
  const Flow *f = arg;
  if (!put_name(s, "parley.workflow")) return 0;
  for (const char *p = f->manifest; *p; ++p)
    if (!put_byte(s, (unsigned char)*p)) return 0;
  return 1;
}

static int workflow(Sink *s, const Flow *f) {
  const unsigned char preamble[] = {0, 97, 115, 109, 1, 0, 0, 0};
  for (size_t i = 0; i < sizeof preamble; ++i)
    if (!put_byte(s, preamble[i])) return 0;
  return section(s, 0, flow_contract, f) && section(s, SECTION_TYPE, flow_types, f) &&
         section(s, 2, flow_imports, f) && section(s, SECTION_FUNCTION, flow_function, f) &&
         section(s, SECTION_MEMORY, flow_memory, f) && section(s, SECTION_EXPORT, flow_exports, f) &&
         section(s, SECTION_CODE, flow_code, f) && section(s, 11, flow_data, f);
}

int target_flow_module(const Flow *f, unsigned char **bytes, size_t *n) {
  Sink s = {0};
  if (!bytes || !n || !flow_verified(f) || !workflow(&s, f)) return 0;
  s.data = malloc(s.count);
  if (!s.data) return 0;
  s.capacity = s.count;
  s.count = 0;
  if (!workflow(&s, f) || s.count != s.capacity || !target_flow_scan(f, s.data, s.count)) {
    free(s.data);
    return 0;
  }
  *bytes = s.data;
  *n = s.count;
  return 1;
}

static int module(Sink *s, const IrProgram *prog) {
  static const unsigned char header[8] = {0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00};
  for (size_t i = 0; i < sizeof header; i++) if (!put_byte(s, header[i])) return 0;
  return section(s, 0, part_abi, prog) && section(s, SECTION_TYPE, part_types, prog) &&
         section(s, SECTION_FUNCTION, part_functions, prog) && section(s, SECTION_MEMORY, part_memory, NULL) &&
         section(s, SECTION_GLOBAL, part_global, NULL) && section(s, SECTION_EXPORT, part_exports, prog) &&
         section(s, SECTION_CODE, part_code, prog);
}

int target_write(const IrProgram *prog, TargetPart part, FILE *out, FILE *err) {
  Sink s = {NULL, 0, err, 0};
  IrBudget max;
  int ok;
  (void)part;
  for (size_t i = 0; i < prog->func_count; i++)
    if (ir_verify(&prog->funcs[i], &max)) return 0;
  if (!module(&s, prog) || !(s.data = malloc(s.count))) {
    if (err) fputs("langc: WASM_SIZE: module exceeds the output budget\n", err);
    return 0;
  }
  s.capacity = s.count;
  s.count = 0;
  ok = module(&s, prog) && s.count == s.capacity && target_scan(prog, s.data, s.count, err) &&
       fwrite(s.data, 1, s.count, out) == s.count;
  if (!ok && err && ferror(out)) fputs("langc: IO: cannot write the Wasm module\n", err);
  free(s.data);
  return ok;
}
