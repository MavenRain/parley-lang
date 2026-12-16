#ifndef LANG_FRONT_DATA_H
#define LANG_FRONT_DATA_H

#include "front/core.h"

/* References to the checked, embedded data signatures. */
const Value *data_type(Machine *m, const char *name);
const Value *result_type(Machine *m, const Value *target);
const Value *turn_result_type(Machine *m);
const Value *dialog_result_type(Machine *m, const Value *summary);
const Value *dialog_result(Machine *m, const Value *replies, const Value *fault);
#define INPUT_COUNT_MAX 64u
const Value *data_point(Machine *m, const char *family, uint32_t tag, const Value *const *args, uint32_t n);
const Value *val_text(Machine *m, TextSpan text);
const Value *data_reduce(Machine *m, Op op, const Value *const *args, uint32_t n);

/* Same value-dependent conditions at admission and on changed bindings. */
int data_premise(Machine *m, const Core *term, const Env *env, uint32_t level);
int codec_accepts(Machine *m, const Value *target);
const Value *decode_cell(Machine *m, const Value *target, TextSpan input);

#endif
