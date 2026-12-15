/* The first-order IR between the front end and the Wasm writer.

   Each value is one unsigned 64-bit word: a Nat, a Flag (0 or 1), a
   constructor tag, or a heap address. Locals are numbered from 0. The
   parameters of an entry are locals 0 to param_count - 1. A heap block is a
   run of 8-byte words. Each call starts with the bump pointer at zero.

   A block contains a tag followed by a word and demand flag per field.
   A demand flag must be zero at the entry boundary. Arithmetic evidence
   must still refer to the same operands when consumed. */
#ifndef LANG_IR_H
#define LANG_IR_H

#include <stddef.h>
#include <stdint.h>

#define IR_WORDS 8192u
#define IR_MAX_LOCALS 1024u
#define IR_MAX_STACK 128u
#define IR_MAX_ARGS 16u
#define IR_MAX_CASES 64u
#define IR_MAX_INPUTS 4096u
#define IR_MAX_STEPS 200000u
#define IR_MAX_MODULE (16u * 1024u * 1024u)

typedef enum {
  IR_SCALAR_NAT,
  IR_SCALAR_FLAG
} IrScalar;

typedef enum {
  IR_OP_ADD,       /* proved to fit */
  IR_OP_SUB,       /* truncates at 0 */
  IR_OP_MUL,       /* proved to fit */
  IR_OP_DIV,       /* unsigned, nonzero divisor */
  IR_OP_MOD,
  IR_OP_EQ,        /* 1 when equal, else 0 */
  IR_OP_LE,        /* 1 when left <= right, else 0 */
  IR_OP_ADD_CARRY, /* 1 when the sum is larger than 2^64 - 1, else 0 */
  IR_OP_MUL_CARRY, /* 1 when the product is larger than 2^64 - 1, else 0 */
  IR_OP_OR         /* bitwise or (the lowering gives it flags only) */
} IrOp;

typedef enum {
  IR_EXPR_CONST,  /* value */
  IR_EXPR_LOCAL,  /* local */
  IR_EXPR_BINARY, /* op left right, with evidence for partial operations */
  IR_EXPR_PROOF,  /* successful branch of a carry or zero test */
  IR_EXPR_LOAD    /* word number field of the block at address left */
} IrExprKind;

typedef struct IrExpr IrExpr;
struct IrExpr {
  IrExprKind kind;
  uint64_t value;
  uint32_t local;
  IrOp op;
  uint32_t field;
  const IrExpr *left;
  const IrExpr *right;
  const IrExpr *proof;
};

typedef struct IrStmt IrStmt;

typedef struct {
  const IrStmt *const *items;
  size_t count;
} IrBlock;

typedef enum {
  IR_STMT_SET,    /* local := expr */
  IR_STMT_ALLOC,  /* local := address of a new block; word k := fields[k] */
  IR_STMT_IF,     /* expr != 0: body, else: otherwise */
  IR_STMT_SWITCH, /* run arms[expr] after proving expr < arm_count */
  IR_STMT_REPEAT, /* counter := expr, then run body counter times */
  IR_STMT_WHILE,  /* counter := expr; run body while counter > 0 and local != 0,
                     counter decreasing by 1 at each run; body sets local */
  IR_STMT_TRAP,   /* always rejected, including in dead code */
  IR_STMT_RETURN  /* return expr */
} IrStmtKind;

struct IrStmt {
  IrStmtKind kind;
  uint32_t local;
  uint32_t counter;
  int walk; /* A spine must reach its end. A bounded unfold may use all fuel. */
  const IrExpr *expr;
  const IrExpr *demand;  /* return only, NULL denotes zero */
  const IrExpr *present; /* return only, NULL for plain scalars */
  const IrExpr *const *fields;
  size_t field_count;
  IrBlock body;
  IrBlock otherwise;
  const IrBlock *arms;
  size_t arm_count;
};

/* One exported entry, with one final RETURN. A bound of 0 is all of Nat. */
typedef struct {
  const char *name;
  const IrScalar *params;
  const uint64_t *bounds;
  size_t param_count;
  IrScalar result;
  int optional;
  uint32_t local_count; /* includes the parameters */
  IrBlock body;
} IrFunc;

typedef struct {
  const IrFunc *funcs;
  size_t func_count;
} IrProgram;

typedef struct {
  unsigned words, stack, steps, inputs;
} IrBudget;

/* NULL on success. A refusal gives the stable diagnostic code. */
const char *ir_verify(const IrFunc *fn, IrBudget *max);
int ir_eval(const IrFunc *fn, const uint64_t *args, uint64_t *result, int *present);

#endif
