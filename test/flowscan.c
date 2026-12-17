/* The independent reader must bind every byte to the checked entry. */
#include "front/check.h"
#include "front/front.h"
#include "front/text.h"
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

static void descriptors(Flow *f) {
  require(f->serial == 1 && f->turn_count == 1, "serial site", 0);
  unsigned char *site = f->data + f->turns[0];
  require(site[0] == 2 && site[3] == 3, "serial cap", 0);
  f->serial = 0;
  require(!flow_verify(f), "unaccounted history", 0);
  f->serial = 1;
  uint32_t reserved = f->budget.event_bytes;
  f->budget.event_bytes = TASK_STORAGE_MAX - f->budget.reply_bytes;
  require(!flow_verify(f), "no space for retained history", 0);
  f->budget.event_bytes = reserved;
  const unsigned char bad[][2] = {
    {0, 1}, {0, 3}, {1, 3}, {2, 1}, {2, 2},
    {3, 0}, {3, 1}, {3, 4}, {3, 65}, {3, 255},
    {4, 0}, {8, 0}, {8, 11}, {11, 255}, {12, 13}, {16, 5}, {20, 5}, {24, 4}, {27, 255}
  };
  for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
    unsigned j = bad[i][0];
    unsigned char saved = site[j];
    site[j] = bad[i][1];
    require(!flow_verify(f), "invalid serial descriptor", i);
    site[j] = saved;
  }
  f->providers = 0;
  require(!flow_verify(f), "missing provider", 0);
  f->providers = 1u << site[1];
  uint32_t pos = 0;
  while (pos < f->count && f->code[pos].op != F_CALL_START) ++pos;
  require(pos < f->count, "start", 0);
  FlowIns saved = f->code[pos];
  FlowIns unused = {F_CONST, saved.dst, 0, 0, 0};
  f->code[pos] = unused;
  require(!flow_verify(f), "orphaned session", 0);
  f->code[pos] = saved;
  require(flow_verify(f), "restored descriptor", 0);
}

/* The loop immediately before the byte reads compares the common prefix.
   Count all argument length specializations, including the empty literal. */
static void prefix_loops(const Flow *flow, uint32_t limit) {
  uint32_t found = 0;
  for (uint32_t i = 1; i < flow->count; ++i) {
    if (flow->code[i].op != F_BYTE || flow->code[i-1].op != F_LOOP) continue;
    require(flow->code[i-1].a == limit, "literal byte limit", i);
    ++found;
  }
  uint32_t inputs = flow->budget.inputs;
  require(found == inputs * (inputs + 1u) / 2u, "number of comparisons", found);
}

static void scan(const char *file, const char *entry, int serial, uint32_t limit) {
  Arena arena;
  Diag diag;
  Machine m;
  char *source;
  size_t len;
  DeclList decls = {0};
  diag_init(&diag);
  arena_init(&arena, (size_t)1 << 30);
  require(read_source(&arena, file, &source, &len, &diag) &&
          front_load(&arena, file, source, len, &decls, &diag) &&
          check_program(&arena, &decls, &m, &diag), "check", 0);
  uint32_t id = 0;
  while (id < m.def_count && strcmp(entry, m.defs[id].name)) ++id;
  Flow *flow = NULL;
  unsigned char *binary = NULL;
  TaskBudget b;
  require(id < m.def_count && task_budget(&m, id, &b) &&
          flow_compile(&m, id, &b, &flow) && target_flow_module(flow, &binary, &len),
          "generate", 0);
  require(target_flow_scan(flow, binary, len), "good bytes", 0);
  if (limit) prefix_loops(flow, limit);
  if (serial) descriptors(flow);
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
  printf("%s byte scan: %zu single-byte mutants and %zu truncations refused\n",
         limit ? entry : serial ? "S8" : "S6", len, len);
  free(copy);
  free(binary);
  flow_free(flow);
  arena_release(&arena);
}

int main(void) {
  scan("test/s6/workflows.lang", "lRace", 0, 0);
  scan("test/s8/turns.lang", "startLog", 1, 0);
  scan("test/s6/boundaries.lang", "reader", 0, TEXT_BYTES_MAX);
  scan("test/s10/compare.lang", "empty", 0, TEXT_BYTES_MAX);
  scan("test/s10/compare.lang", "tags", 0, 3);
  scan("test/s10/compare.lang", "reverseTags", 0, 3);
  scan("test/s10/compare.lang", "allEmpty", 0, 1);
  return 0;
}
