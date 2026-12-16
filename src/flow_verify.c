/* Check the register program independently of Wasm layout. No arbitrary
   jumps or function calls exist. Count both arms of a branch. All loop
   back edges must pass a decreasing counter initialized by a literal. */
#include "flow.h"
#include "front/data.h"
#include "front/text.h"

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
      return i->dst && b < n && !c;
    case F_CALL_WAIT:
      return i->dst == F_READY && !a && !b && !c;
    case F_CALL_READ:
      return i->dst && a < n && b < n && c < n;
    case F_CALL_CANCEL:
      return i->dst && a < n && !b && !c;
  }
  return 0;
}

static uint32_t word(const unsigned char *p) {
  return p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Alternatives can share a budget, never a descriptor. Check each
   site's full fuel against that budget without summing disjoint arms. */
static int descriptors(const Flow *f) {
  const TaskBudget *b = &f->budget;
  uint32_t serial = 0, providers = 0, previous = FLOW_BASE;
  if (b->prompts > TASK_PROMPTS_MAX || b->inputs > INPUT_COUNT_MAX ||
      b->input_bytes > TEXT_BYTES_MAX) return 0;
  uint64_t fixed = TASK_FIXED_MS + b->inputs * (b->input_bytes + 1u);
  for (uint32_t i = 0; i < f->turn_count; ++i) {
    uint32_t at = f->turns[i];
    if ((at & 3u) || at < previous + 8 || at > f->size - FLOW_DESC) return 0;
    const unsigned char *p = f->data + at;
    uint32_t n = p[3], model = word(p+4);
    if (p[0] == FLOW_ABI && !n) n = 1;
    else if (p[0] == 2 && n >= 2) serial = 1;
    else return 0;
    if (n > b->prompts || p[1] > 2 || p[2] > 1 || (p[2] && !b->writes)) return 0;
    providers |= 1u << p[1];
    if ((model & 3u) || model < previous || model > at - 8) return 0;
    uint32_t len = word(f->data + model);
    if (len > TEXT_BYTES_MAX || len > at - model - 8 ||
        word(f->data + model + 4) != model + 8 ||
        !text_valid((const char *)f->data + model + 8, len)) return 0;
    uint32_t ms = word(p+8), reply = word(p+12), event = word(p+16);
    uint32_t events = word(p+20), cleanup = word(p+24);
    if (!ms || ms > INT32_MAX || cleanup > INT32_MAX || events > 4096u ||
        reply > TEXT_BYTES_MAX || event > TEXT_BYTES_MAX ||
        n * events > b->events || n * reply > b->reply_bytes ||
        (uint64_t)n * events * event > b->event_bytes ||
        fixed + n * ((uint64_t)ms + cleanup + events + 2u) > b->wall_ms) return 0;
    previous = at + FLOW_DESC;
  }
  uint64_t history = serial ? b->prompts * TEXT_BYTES_MAX + (uint64_t)b->reply_bytes : 0;
  return serial == f->serial && providers == f->providers &&
         b->session_bytes == history && history + b->reply_bytes + b->event_bytes <= TASK_STORAGE_MAX;
}

static int measure(const Flow *f, uint32_t *stack, uint32_t *work) {
  Frame frame[FLOW_STACK];
  uint32_t depth = 0, peak = 0, steps = 0, visits = 1, loops = 0;
  if (!f || !f->code || !f->data || !f->count || f->count > FLOW_CODE ||
      f->code[f->count-1].op != F_RETURN || f->locals <= F_RESERVED ||
      f->locals > FLOW_LOCALS || f->turn_count > FLOW_WATCHES ||
      f->size < FLOW_BASE || f->size > FLOW_DATA_MAX ||
      f->heap < f->size || f->heap > FLOW_BYTES || f->arena > FLOW_BYTES - f->heap ||
      f->pages != (f->heap + f->arena + 65535u) / 65536u || !descriptors(f)) return 0;
  uint32_t starts = 0;
  for (uint32_t j = 0; j < f->count; ++j) {
    const FlowIns *i = &f->code[j];
    if (!signature(f, i) || visits > FLOW_STEPS - steps) return 0;
    if (i->op == F_CALL_START &&
        (starts >= f->turn_count || i->a != f->turns[starts++])) return 0;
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
  if (depth || !loops || starts != f->turn_count) return 0;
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
