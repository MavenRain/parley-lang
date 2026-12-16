/* The independent reader must bind every byte to the checked entry. */
#include "front/check.h"
#include "front/front.h"
#include "flow.h"
#include "target.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void require(int good, const char *name, size_t at) {
  if (!good) {
    fprintf(stderr, "workflow scan control failed at %zu: %s\n", at, name);
    exit(1);
  }
}

int main(void) {
  Arena arena;
  Diag diag;
  Machine m;
  char *source;
  size_t len;
  DeclList decls = {0};
  const char *file = "test/s6/workflows.lang";
  diag_init(&diag);
  arena_init(&arena, (size_t)1 << 30);
  require(read_source(&arena, file, &source, &len, &diag) &&
          front_load(&arena, file, source, len, &decls, &diag) &&
          check_program(&arena, &decls, &m, &diag), "check", 0);
  uint32_t id = 0;
  while (id < m.def_count && strcmp("lRace", m.defs[id].name)) ++id;
  Flow *flow = NULL;
  unsigned char *binary = NULL;
  TaskBudget b;
  require(id < m.def_count && task_budget(&m, id, &b) &&
          flow_compile(&m, id, &b, &flow) && target_flow_module(flow, &binary, &len),
          "generate", 0);
  require(target_flow_scan(flow, binary, len), "good bytes", 0);
  --flow->steps;
  require(!target_flow_scan(flow, binary, len), "work claim", 0);
  ++flow->steps;
  --flow->stack;
  require(!target_flow_scan(flow, binary, len), "control claim", 0);
  ++flow->stack;
  size_t loop = 0;
  while (loop < flow->count && flow->code[loop].op != F_LOOP) ++loop;
  require(loop + 1 < flow->count, "loop", loop);
  FlowIns saved = flow->code[loop+1];
  FlowIns bad = {F_CONST, flow->code[loop].dst, 99, 0, 0};
  flow->code[loop+1] = bad;
  require(!flow_verify(flow), "overwrite induction variable", loop);
  flow->code[loop+1] = saved;
  require(flow_verify(flow), "restored", loop);
  require(!target_flow_scan(flow, NULL, len) && !target_flow_scan(flow, binary, 0) &&
          !target_flow_scan(flow, binary, SIZE_MAX), "invalid spans", 0);
  unsigned char *copy = malloc(len + 1);
  require(copy != NULL, "copy", 0);
  memcpy(copy, binary, len);
  copy[len] = 0;
  require(!target_flow_scan(flow, copy, len + 1), "trailing byte", len);
  for (size_t i = 0; i < len; ++i) {
    copy[i] ^= 1;
    require(!target_flow_scan(flow, copy, len), "mutation accepted", i);
    copy[i] ^= 1;
    require(!target_flow_scan(flow, copy, i), "truncation accepted", i);
  }
  printf("S6 byte scan: %zu single-byte mutants and %zu truncations refused\n", len, len);
  free(copy);
  free(binary);
  flow_free(flow);
  arena_release(&arena);
  return 0;
}
