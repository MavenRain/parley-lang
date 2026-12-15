/* Run a certified entry with a fixed local array and one page of words.
   Recheck demands, bounds and arithmetic here. The differential test
   compares this interpreter with source normalization and both engines. */
#include "ir.h"

typedef struct {
  uint64_t locals[IR_MAX_LOCALS];
  uint64_t words[IR_WORDS];
  uint32_t next, steps;
  uint64_t value;
  int present;
} Frame;

static int eval(Frame *f, const IrExpr *e, uint64_t *out) {
  uint64_t x, y;
  switch (e->kind) {
  case IR_EXPR_LOCAL: *out = f->locals[e->local]; return 1;
  case IR_EXPR_CONST: *out = e->value; return 1;
  case IR_EXPR_LOAD:
    if (!eval(f, e->left, &x) || x >= f->next || e->field >= f->next - x) return 0;
    *out = f->words[x + e->field];
    return 1;
  case IR_EXPR_PROOF:
    if (e->op == IR_OP_EQ) return eval(f, e->left, out) && *out != 0;
    *out = 0;
    return 1;
  case IR_EXPR_BINARY: break;
  }
  if (!eval(f, e->left, &x) || !eval(f, e->right, &y)) return 0;
  switch (e->op) {
  case IR_OP_ADD:
    if (x > UINT64_MAX - y) return 0;
    *out = x + y;
    break;
  case IR_OP_MUL:
    if (y && x > UINT64_MAX / y) return 0;
    *out = x * y;
    break;
  case IR_OP_DIV:
    if (!y) return 0;
    *out = x / y;
    break;
  case IR_OP_MOD:
    if (!y) return 0;
    *out = x % y;
    break;
  case IR_OP_ADD_CARRY: *out = x > UINT64_MAX - y; break;
  case IR_OP_MUL_CARRY: *out = y && x > UINT64_MAX / y; break;
  case IR_OP_EQ: *out = x == y; break;
  case IR_OP_LE: *out = x <= y; break;
  case IR_OP_OR: *out = x | y; break;
  case IR_OP_SUB: *out = x > y ? x - y : 0; break;
  }
  return 1;
}

static int run(Frame *f, const IrBlock *block) {
  for (size_t i = 0; i < block->count; i++) {
    const IrStmt *s = block->items[i];
    uint64_t x = 0;
    if (++f->steps > IR_MAX_STEPS) return 0;
    if (s->kind != IR_STMT_ALLOC && !eval(f, s->expr, &x)) return 0;
    switch (s->kind) {
    case IR_STMT_SET: f->locals[s->local] = x; break;
    case IR_STMT_ALLOC:
      if (s->field_count > IR_WORDS - f->next) return 0;
      for (size_t k = 0; k < s->field_count; k++)
        if (!eval(f, s->fields[k], &f->words[f->next + k])) return 0;
      f->locals[s->local] = f->next;
      f->next += (uint32_t)s->field_count;
      break;
    case IR_STMT_IF:
      if (x > 1 || !run(f, x ? &s->body : &s->otherwise)) return 0;
      break;
    case IR_STMT_SWITCH:
      if (x >= s->arm_count || !run(f, &s->arms[x])) return 0;
      break;
    case IR_STMT_REPEAT:
    case IR_STMT_WHILE:
      while (x) {
        if (++f->steps > IR_MAX_STEPS) return 0;
        if (s->kind == IR_STMT_WHILE) {
          if (f->locals[s->local] > 1) return 0;
          if (!f->locals[s->local]) break;
        }
        if (!run(f, &s->body)) return 0;
        --x;
      }
      if (s->walk && f->locals[s->local]) return 0;
      break;
    case IR_STMT_TRAP: return 0;
    case IR_STMT_RETURN:
      f->value = x;
      if (s->demand && (!eval(f, s->demand, &x) || x)) return 0;
      if (s->present) {
        if (!eval(f, s->present, &x) || x > 1) return 0;
        f->present = (int)x;
      }
      break;
    }
  }
  return 1;
}

int ir_eval(const IrFunc *fn, const uint64_t *args, uint64_t *result, int *present) {
  Frame frame = {0};
  IrBudget max;
  if (ir_verify(fn, &max)) return 0;
  for (size_t i = 0; i < fn->param_count; i++) {
    if (fn->bounds[i] && args[i] >= fn->bounds[i]) return 0;
    frame.locals[i] = args[i];
  }
  frame.present = 1;
  if (!run(&frame, &fn->body) || frame.next > max.words || frame.steps > max.steps ||
      (fn->result == IR_SCALAR_FLAG && frame.value > 1) || (!frame.present && frame.value)) return 0;
  *result = frame.value;
  *present = frame.present;
  return 1;
}
