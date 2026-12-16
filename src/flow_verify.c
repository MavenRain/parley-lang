/* Check the register program independently of Wasm layout. No arbitrary
   jumps or function calls exist. Count both arms of a branch. All loop
   back edges must pass a decreasing counter initialized by a literal. */
#include "flow.h"

typedef struct {
  FlowOp kind;
  uint32_t counter, previous;
} Frame;

static int signature(const Flow *f, const FlowIns *i) {
  uint32_t a = i->a, b = i->b, c = i->c, n = f->locals;
  if (i->dst >= n) return 0;
  switch (i->op) {
    case F_CONST:
      return i->dst && !b && !c;
    case F_MOVE:
      return i->dst && a < n && !b && !c;
    case F_ADD: case F_SUB: case F_EQ: case F_NE: case F_LT: case F_GT:
    case F_AND: case F_OR: case F_SHR: case F_NAT_EQ: case F_NAT_LE:
      return i->dst && a < n && b < n && !c;
    case F_LOAD:
      return i->dst && a < n && b <= 1024 && !(b & 3u) && !c;
    case F_BYTE:
      return i->dst && a < n && !b && !c;
    case F_STORE:
      return !i->dst && a < n && b <= 1024 && !(b & 3u) && c < n;
    case F_IF: case F_REPEAT: case F_RETURN:
      return !i->dst && a < n && !b && !c;
    case F_END: case F_ELSE:
      return !i->dst && !a && !b && !c;
    case F_LOOP:
      return i->dst >= F_RESERVED && a && a <= FLOW_STEPS && !b && !c;
    case F_CALL_START:
      if (!i->dst || b >= n || c || a < FLOW_BASE || a > f->size - FLOW_DESC) return 0;
      for (uint32_t k = 0; k < f->turn_count; ++k)
        if (a == f->turns[k]) return 1;
      return 0;
    case F_CALL_WAIT:
      return i->dst == F_READY && !a && !b && !c;
    case F_CALL_READ:
      return i->dst && a < n && b < n && c < n;
    case F_CALL_CANCEL:
      return i->dst && a < n && !b && !c;
  }
  return 0;
}

static int measure(const Flow *f, uint32_t *stack, uint32_t *work) {
  Frame frame[FLOW_STACK];
  uint32_t depth = 0, peak = 0, steps = 0, visits = 1, loops = 0;
  if (!f || !f->code || !f->data || !f->count || f->count > FLOW_CODE ||
      f->code[f->count-1].op != F_RETURN || f->locals <= F_RESERVED ||
      f->locals > FLOW_LOCALS || f->turn_count > FLOW_WATCHES ||
      f->size < FLOW_BASE || f->size > FLOW_DATA_MAX ||
      f->heap < f->size || f->heap > FLOW_BYTES || f->arena > FLOW_BYTES - f->heap ||
      f->pages != (f->heap + f->arena + 65535u) / 65536u) return 0;
  for (uint32_t j = 0; j < f->count; ++j) {
    const FlowIns *i = &f->code[j];
    if (!signature(f, i) || visits > FLOW_STEPS - steps) return 0;
    steps += visits;
    if (i->dst) {
      for (uint32_t k = 0; k < depth; ++k)
        if (frame[k].counter == i->dst) return 0;
    }
    if (i->op == F_IF || i->op == F_LOOP) {
      /* Allow a further frame for an access or loop guard, three
         operands for read and the outer function label. */
      if (depth + 6u > FLOW_STACK) return 0;
      Frame current = {i->op, i->dst, visits};
      frame[depth++] = current;
      if (depth > peak) peak = depth;
      if (i->op == F_LOOP) {
        ++loops;
        if (visits > FLOW_STEPS / i->a) return 0;
        visits *= i->a;
      }
    } else if (i->op == F_ELSE) {
      if (!depth || frame[depth-1].kind != F_IF) return 0;
      frame[depth-1].kind = F_ELSE;
    } else if (i->op == F_END || i->op == F_REPEAT) {
      if (!depth || (frame[depth-1].kind == F_LOOP) != (i->op == F_REPEAT)) return 0;
      visits = frame[--depth].previous;
    }
  }
  if (depth || !loops) return 0;
  *stack = peak + 5u;
  *work = steps;
  return 1;
}

int flow_verify(Flow *f) {
  return f && measure(f, &f->stack, &f->steps);
}

int flow_verified(const Flow *f) {
  uint32_t stack, work;
  return measure(f, &stack, &work) && stack == f->stack && work == f->steps &&
         f->manifest && *f->manifest;
}
