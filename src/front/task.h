#ifndef LANG_FRONT_TASK_H
#define LANG_FRONT_TASK_H

#include "front/core.h"

/* The path schemata admit small type variables. A concrete observer
   must also satisfy this check after every substitution, with open=0. */
int task_data(Machine *m, const Value *type, int open);
int dialog_value(Machine *m, const Value *value, uint32_t level);

#define TASK_PROMPTS_MAX 64u
#define TASK_DEPTH_MAX 256u
#define TASK_NODES_MAX 8192u
#define TASK_STORAGE_MAX (512u * 1024u * 1024u)

/* The mock uses a virtual clock. Charge one microsecond per available
   evaluator tick and one millisecond each for launch and shutdown.
   A turn reserves a setup tick, a terminal tick and one ms per notice.
   Real adapters need an independently verified host envelope. */
#define TASK_FIXED_MS (2u + (EVAL_FUEL_STEPS + 999u) / 1000u)

typedef struct {
  uint32_t turn_ms, reply_bytes, event_bytes, events, cleanup_ms;
} TurnLimits;

typedef struct {
  uint32_t prompts, wall_ms, events, event_bytes, reply_bytes;
  uint32_t inputs, input_bytes;
  int writes;
  /* Recomputed from checked sites on replay, outside the format 1 record. */
  uint32_t session_bytes;
} TaskBudget;

int turn_limits(Machine *m, const Value *limits, TurnLimits *out);
int task_entry(const Machine *m, const Value *type);
/* A zero wall_ms marks a definition outside the executable fragment. */
int task_budget(Machine *m, uint32_t index, TaskBudget *out);

/* Track leading Type 0 parameters that flow into Task or done, so
   specialization checks run even behind non-Task return types and dead arms. */
void def_compute_task_params(Machine *m, DefInfo *d);
int core_term_task_param(Machine *m, const Core *k, uint32_t arg_idx);
int core_has_unapplied_task_params(Machine *m, const Core *k, const Value *type, uint32_t applied);

#endif
