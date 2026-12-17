/* The file command's summary. Nothing is shared with a later request. */
#ifndef PARLEY_CHECK_JSON_H
#define PARLEY_CHECK_JSON_H

#include "front/base.h"

typedef struct {
  const char *name;
  uint32_t prompts;
  uint32_t wall_ms;
} CheckEntry;

typedef struct {
  size_t parsed;
  uint32_t typed;
  uint32_t laws_discharged;
  size_t entry_count;
  CheckEntry *entries;
} CheckReport;

/* Emit one LF-terminated parley-check-v1 record or return 0 on output failure. */
int check_json_write(FILE *out, const CheckReport *report, int ok, const Diag *diag);

#endif
