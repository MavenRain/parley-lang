/* B8 to first-order Wasm. A register holds a u32 or a byte address.
   Access instructions carry the base register and a constant offset.
   The encoder and reader both require an unsigned guard before access. */
#ifndef PARLEY_FLOW_H
#define PARLEY_FLOW_H

#include "front/task.h"

#define FLOW_ABI 1u
#define FLOW_PAGES 512u
#define FLOW_BYTES (FLOW_PAGES * 65536u)
#define FLOW_DATA_MAX (4u << 20)
#define FLOW_LOCALS 8192u
#define FLOW_STACK 128u
#define FLOW_STEPS 20000000u
#define FLOW_CODE 200000u
#define FLOW_HEADER 160u
#define FLOW_DESC 28u
#define FLOW_INPUT 8u
#define FLOW_BASE (FLOW_INPUT + 8u * TASK_PROMPTS_MAX)
#define FLOW_WATCHES 4096u

/* Four local registers have permanent roles. Zero is never assigned.
   The first word in memory is the single-use latch, the second is argc. */
enum {F_ZERO, F_HEAP, F_READY, F_ARGC, F_RESERVED};
enum {F_START, F_WAIT, F_READ, F_CANCEL, F_IMPORTS};

typedef enum {
  F_CONST, F_MOVE, F_ADD, F_SUB, F_EQ, F_NE, F_LT, F_GT, F_AND, F_OR, F_SHR,
  F_LOAD, F_BYTE, F_STORE, F_NAT_EQ, F_NAT_LE,
  F_IF, F_ELSE, F_END, F_LOOP, F_REPEAT, F_RETURN,
  F_CALL_START, F_CALL_WAIT, F_CALL_READ, F_CALL_CANCEL
} FlowOp;

typedef struct {
  FlowOp op;
  uint32_t dst, a, b, c;
} FlowIns;

typedef struct Flow {
  FlowIns *code;
  unsigned char *data;
  char *manifest;
  uint32_t count, size, pages, stack, locals, steps, heap, arena;
  uint32_t providers, turn_count, serial;
  uint32_t turns[FLOW_WATCHES];
  TaskBudget budget;
} Flow;

/* A null output discharges the same resource and demand obligations
   on check and database replay, without serializing a mock dictionary. */
int flow_compile(Machine *m, uint32_t index, const TaskBudget *budget, Flow **out);
int flow_verify(Flow *f);
int flow_verified(const Flow *f);
int flow_manifest(Machine *m, Flow *f);
void flow_free(Flow *f);
int flow_file(Machine *m, const Flow *f, const char *path, int scan, int bytes, FILE *reply);

#endif
