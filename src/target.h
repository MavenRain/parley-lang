/* The Wasm writer and its independent byte reader. */
#ifndef LANG_TARGET_H
#define LANG_TARGET_H

#include <stdio.h>

#include "ir.h"

typedef enum {
  TARGET_PART_MAIN,
  TARGET_PART_RUNTIME /* The kit's --runtime alias emits the same module. */
} TargetPart;

extern const char target_name[];

/* Write one ABI line with the name, result and parameter types. */
int target_abi_line(const IrFunc *fn, FILE *out, FILE *err);

/* Writes PART of the target for PROG. Returns 1, or 0 after a message on ERR. */
int target_write(const IrProgram *prog, TargetPart part, FILE *out, FILE *err);

/* Validate actual bytes against the proved IR before writing. */
int target_scan(const IrProgram *prog, const unsigned char *bytes, size_t n, FILE *err);

struct Flow;
int target_flow_module(const struct Flow *f, unsigned char **bytes, size_t *n);
int target_flow_scan(const struct Flow *f, const unsigned char *bytes, size_t n);

#endif
