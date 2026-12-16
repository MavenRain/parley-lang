#ifndef LANG_FRONT_MOCK_H
#define LANG_FRONT_MOCK_H

#include "front/task.h"

/* The language receives only result. All other observations belong to
   the runner and its C conformance tests. */
typedef struct {
  const Value *result;
  uint32_t started, terminals, cancelled, events;
  uint32_t opened, closed, steps, reused;
  uint32_t finished, stamp, settled, charged_ms;
  TextSpan preview;
} MockReport;

int mock_run(Machine *m, uint32_t index, const TaskBudget *budget,
             const char *world, size_t len, int argc, char **argv, MockReport *report);

#endif
