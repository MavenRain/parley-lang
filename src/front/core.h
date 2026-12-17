/* Core terms, values and the evaluator.

   The checker (front/check.c) writes core terms. Evaluation is normalization
   by evaluation: each value is a normal form. A neutral value (VAL_VAR,
   VAL_APP, VAL_STUCK) is stuck on a variable. No value is a trap: an
   operation that can overflow takes the evidence that it does not (AddFits
   and MulFits), and a divisor is a NonZero Nat. */
#ifndef LANG_FRONT_CORE_H
#define LANG_FRONT_CORE_H

#include "front/ast.h"
#include "front/base.h"

#define EVAL_DEPTH_LIMIT 2000u
#define EVAL_FUEL_STEPS 20000000u

/* The core names: type formers, constructors and operations. */
typedef enum {
  OP_NAT,
  OP_FLAG,
  OP_UNIT,
  OP_PROD,
  OP_SUM,
  OP_OPTION,
  OP_LIST,
  OP_FAMILY,
  OP_UNIT_VAL,
  OP_FLAG_YES,
  OP_FLAG_NO,
  OP_PAIR,
  OP_INL,
  OP_INR,
  OP_NONE,
  OP_SOME,
  OP_NIL,
  OP_CONS,
  OP_PACK,
  OP_CTOR,
  OP_FIRST,
  OP_SECOND,
  OP_EITHER,
  OP_OPTION_ELIM,
  OP_ELIM,
  OP_PURE,
  OP_MAP,
  OP_BIND,
  OP_FOLD_NAT,
  OP_FOLD_LIST,
  OP_FOLD_FAMILY,
  OP_UNFOLD,
  OP_FILTER,
  OP_WITNESS,
  OP_PAYLOAD,
  OP_NAT_ADD,
  OP_NAT_SUB,
  OP_NAT_EQ,
  OP_NAT_LE,
  OP_FLAG_IF,
  OP_NAT_DIV,
  OP_NAT_MOD,
  OP_PROJ,
  OP_INTERVAL, /* the sort I: never a type, only the type of an interval term */
  OP_TRANSP,   /* transp L phi a: L a line (a path value in U), phi a face */
  OP_SYSTEM,   /* a system: key0, branch0, key1, branch1, ...; each branch a PLAM */
  OP_HCOMP,    /* hcomp A phi sys u0: phi a face, sys an OP_SYSTEM value */
  OP_FIN,      /* Fin n: the numbers below n; a value is a VAL_NAT literal */
  OP_FIN_ADD,  /* finAdd n a b: (a + b) mod n */
  OP_FIN_NEG,  /* finNeg n a: (n - a) mod n */
  OP_FIN_CASE, /* finAll case: k, body0, ..., body(n-1); body j at the literal j */
  OP_GLUE,     /* Glue A phi sys: a type; sys as in OP_HCOMP, each branch pack T e */
  OP_GLUE_ELEM, /* glue: phi, sys, a; sys as in OP_HCOMP, each branch t */
  OP_UNGLUE,   /* unglue: A, phi, sys, g; stuck when no rule applies */
  /* NonZero Nat carries the divisor and rules out zero. */
  OP_NONZERO,      /* NonZero Nat: a type */
  OP_NONZERO_OF,   /* nonZero x: some x, or none when x is 0 */
  OP_NONZERO_VALUE, /* nonZeroValue x: the base value; stuck on an open x */
  /* Overflow evidence. A value
     of AddFits a b is the fact that a + b is at most 2^64 - 1. MulFits a b
     is the same fact for a * b. natAdd and natMul take it as argument 3. */
  OP_ADD_FITS,    /* AddFits a b: a type */
  OP_MUL_FITS,    /* MulFits a b: a type */
  OP_FITS,        /* fits: the one closed value of each evidence type */
  OP_ADD_FITS_OF, /* addFits a b: some fits, or none when a + b overflows */
  OP_MUL_FITS_OF, /* mulFits a b: some fits, or none when a * b overflows */
  OP_NAT_MUL,     /* natMul a b w: a * b, with w : MulFits a b */
  OP_FIN_VALUE,   /* finValue n i : Nat when i : Fin n */
  OP_TEXT,        /* discrete cell of bounded UTF-8 literals */
  OP_APPEND,
  OP_LENGTH,
  OP_COMPARE,
  OP_DECODE,
  OP_TASK,
  OP_DONE,
  OP_THEN,
  OP_BOTH,
  OP_RACE,        /* first on tasks, distinct from product projection */
  OP_WATCH,
  OP_TASK_CELL,   /* a checked pair of faces and an interval */
  OP_DIALOG,      /* guarded description, never a session handle */
  OP_DIALOG_INTRO, /* closed state type, transition and seed */
  OP_STEP,
  OP_CONVERSE,
  OP_WATCH_DIALOG, /* also retains the checked summary type for zero fuel */
} Op;

typedef enum {
  THEN_LEFT, THEN_RIGHT, THEN_ASSOC,
  BOTH_SWAP, BOTH_ASSOC, BOTH_LEFT, BOTH_RIGHT,
  FIRST_SWAP, FIRST_ASSOC, TASK_CELL_COUNT
} TaskCell;

/* The instance of pure, map, bind and filter (formers F5 and F8). */
typedef enum {
  CARRIER_OPTION,
  CARRIER_LIST,
  CARRIER_SUM
} Carrier;

typedef enum {
  CORE_VAR,    /* index: de Bruijn index */
  CORE_GLOBAL, /* index: definition number */
  CORE_NAT,    /* nat */
  CORE_UNIV,   /* Type nat */
  CORE_LAM,    /* fun name => b; a retains an explicit annotation for checks */
  CORE_PI,     /* (name : a) -> b */
  CORE_SIGMA,  /* Sigma (name : a) b */
  CORE_APP,    /* a b */
  CORE_OP,     /* a core name with all of its arguments */
  CORE_PLAM,   /* fun name => b, name an interval variable */
  CORE_PAPP,   /* a @ b; args[0], args[1]: the two ends of the path a */
  CORE_PATHP,  /* PathP (fun name => b) args[0] args[1] */
  CORE_IZERO,  /* i0 */
  CORE_IONE,   /* i1 */
  CORE_INEG,   /* ~a */
  CORE_IMEET,  /* a /\ b */
  CORE_IJOIN,  /* a \/ b */
  CORE_TEXT,
} CoreKind;

typedef struct Core Core;
struct Core {
  CoreKind kind;
  TextSpan text;
  uint32_t index;
  uint64_t nat;
  Op op;
  /* OP_FAMILY, OP_FOLD_FAMILY: the family. OP_CTOR, OP_PROJ: the
     constructor. OP_PURE, OP_MAP, OP_BIND, OP_FILTER: the Carrier. */
  uint32_t inst;
  uint32_t field; /* OP_PROJ: the field number */
  const char *name;
  const Core *a;
  const Core *b;
  const Core *const *args;
  uint32_t argc;
};

typedef enum {
  VAL_NAT,
  VAL_TEXT,
  VAL_UNIV,
  VAL_LAM,
  VAL_PI,
  VAL_SIGMA,
  VAL_OP,   /* a canonical value or a type */
  VAL_VAR,  /* neutral: a variable at a de Bruijn level */
  VAL_APP,  /* neutral: a neutral function applied to a value */
  VAL_STUCK, /* neutral: an operation with a neutral scrutinee */
  VAL_PLAM,  /* a path abstraction (a closure on an interval variable) */
  VAL_PATHP, /* a path type: the line is the closure, args[0..1] the ends */
  VAL_IVAL,  /* an interval term in normal form */
  VAL_PAPP,  /* neutral: a neutral path at an interval value */
} ValKind;

/* An interval literal is level * 2 + 1 for a negated variable, else
   level * 2. A conjunction is a sorted array of distinct literals. */
typedef struct {
  const uint32_t *lits;
  uint32_t count;
} IConj;

/* The closure of a LAM or PLAM value. CLOS_CORE stores a syntax closure
   (env + body). Each other tag is a closure of a Kan rule: ARGS holds its
   values, L is the line and phi the face. */
typedef enum {
  CLOS_CORE,
  CLOS_LINE_PART, /* PLAM: r |-> the type argument FIELD of L(r); args: L */
  CLOS_PI_DOM,    /* PLAM: j |-> the domain of L(r \/ ~j); args: L, r */
  CLOS_PI_COD,    /* PLAM: i |-> B(i) (x'(i)); args: L, phi, x */
  CLOS_PI_BACK,   /* PLAM: r |-> pi_back L phi x r; args: L, phi, x */
  CLOS_TRANSP_PI, /* LAM: x |-> transp B' phi (f (x'(i0))); args: L, phi, f */
  CLOS_SIGMA_DOM, /* PLAM: j |-> the domain of L(r /\ j); args: L, r */
  CLOS_SIGMA_COD, /* PLAM: i |-> B(i) (a'(i)); args: L, phi, u */
  CLOS_SIGMA_UP,  /* PLAM: r |-> sigma_up L phi u r; args: L, phi, u */
  CLOS_HFILL,     /* PLAM: r |-> hfill A phi sys u r; args: A, phi, sys, u */
  /* A SYS tag is the map of one branch b of a system. */
  CLOS_CONST,          /* PLAM: _ |-> v; args: v */
  CLOS_SYS_APP,        /* PLAM: i |-> b i x; args: b, x */
  CLOS_SYS_PAPP,       /* PLAM: i |-> b i @ j; args: b, j, a, b1 (the ends) */
  CLOS_SYS_SIGMA,      /* PLAM: i |-> the part FIELD of b i; args: b */
  CLOS_SYS_PROD,       /* PLAM: i |-> the part FIELD (first/second) of b i; args: b */
  CLOS_SYS_APPLY,      /* PLAM: i |-> f (b i); args: b, f */
  CLOS_SYS_ARG,        /* PLAM: i |-> the argument FIELD of b i; args: b */
  CLOS_SYS_MEET,       /* PLAM: j |-> b (i /\ j); args: b, i */
  CLOS_COMP_BRANCH,    /* PLAM: i |-> transp (fun j => L (i \/ j)) i (b i); args: b, L */
  CLOS_LINE_JOIN,      /* PLAM: j |-> L (i \/ j); args: L, i */
  CLOS_HCOMP_PI,       /* LAM: x |-> hcomp (B x) phi (sys x) (u0 x); args: A, phi, sys, u0 */
  CLOS_HCOMP_PATHP,    /* PLAM: j |-> hcomp (A j) ...; args: A, phi, sys, u0 */
  CLOS_SIGMA_FILL_COD, /* PLAM: i |-> B (hfill A phi sys u i); args: A, phi, sys, u */
  CLOS_TRANSP_PATHP,   /* PLAM: r |-> comp of p0 @ r (rule 7); args: L, phi, p0 */
  CLOS_PATHP_LINE,     /* PLAM: i |-> L(i) at r; args: L, r */
  CLOS_PATHP_END,      /* PLAM: i |-> the end FIELD of L(i); args: L */
  CLOS_SYS_FOLD,       /* PLAM: j |-> fold (b j) with the cases and RES of F; args: b, F (a stuck fold); field: the family */
  /* transp at a family with parameters. */
  CLOS_FAMILY_FIELD,   /* PLAM: r |-> the type of the point field FIELD of the constructor of v at the parameters of L(r) and the fills at r of the earlier fields (item 13); args: L, v, phi */
  CLOS_SYS_TRANSP,     /* PLAM: j |-> transp L phi (b j); args: b, L, phi */
  CLOS_LINE_MEET,      /* PLAM: j |-> L (i /\ j); args: L, i */
  CLOS_FOLD_PATH,      /* PLAM: k |-> fold (p @ k) with the cases and RES of F; args: p, a, b (the ends of p), F (a stuck fold); field: the family */
  CLOS_FOLD_FACE,      /* PLAM: k |-> fold (X at the first interval E, the second k) with the cases and RES of F; args: X, E, F (a stuck fold); field: the family */
  /* transp at Glue. FIELD is the fresh level of the key KEYF. */
  CLOS_GLUE_BASE,      /* PLAM: r |-> A(r) of the Glue line L; args: L */
  CLOS_GLUE_T,         /* PLAM: j |-> T(r /\ j) of the branch KEYF; args: L, keyf, r */
  CLOS_GLUE_FILL,      /* PLAM: r |-> witness (e r) (transpFill T psi u0 r); args: L, keyf, psi, u0 */
  CLOS_CONTR_AT,       /* PLAM: j |-> c x @ j, c a contraction; args: c, x, center */
  CLOS_PATH_REV,       /* PLAM: j |-> w @ ~j; args: w, a, b (the ends of w) */
  CLOS_SYS_UNGLUE,     /* PLAM: j |-> unglue (b j) at the Glue type G; args: b, G */
  CLOS_GLUE_HFILL,     /* PLAM: j |-> witness e (hfill T psi u u0 j); args: pack T e, psi, u, u0 */
  CLOS_SYS_RESTRICT,   /* PLAM: j |-> b j restricted to the Glue key K; args: b, K */
  CLOS_EQUIV_LINE,     /* PLAM: j |-> Equiv T (b (~j)) (hcomp in U); args: b, T */
} ClosTag;

typedef struct Value Value;
typedef struct Env Env;

/* A projection, case split or fold retains its own scope while the
   scrutinee reduces. An empty observer denotes an ordinary argument. */
typedef struct {
  const Core *term;
  const Env *env;
} Observer;

/* An argument, recursive result or deferred Kan transport/fill. Demand computes it at most once. */
typedef struct {
  const Core *term;
  const Env *scope;
  Observer observer;
  const Value *kan_fn;
  const Value *kan_arg;
  const Value *forced;
  int opaque;
} Deferred;

/* Lazy endpoints of a VAL_PATHP value: evaluated in the closure's env on demand. */
typedef struct {
  const Core *cores[2];
  const Value *vals[2];
  int opaque;
} PathEnds;

/* The head is de Bruijn index 0. */
struct Env {
  const Value *value;
  const Env *next;
  Deferred *deferred;
};

struct Value {
  ValKind kind;
  TextSpan text;
  uint64_t nat; /* NAT: the number. UNIV: the level. VAR: the level. */
  Op op;        /* OP, STUCK */
  uint32_t inst;
  uint32_t field;
  const Value *const *args;
  uint32_t argc;
  const char *name; /* LAM, PI, SIGMA: the binder */
  const Value *dom; /* PI, SIGMA: the domain. APP, PAPP: the function. */
  const Value *arg; /* APP, PAPP: the argument. A PI with no body: the codomain. */
  const Env *env;   /* LAM, PI, SIGMA, PLAM, PATHP: the closure */
  const Core *body;
  PathEnds *path_ends; /* PATHP: lazy endpoint cores and cached values */
  ClosTag tag;      /* LAM, PLAM: CLOS_CORE, or a Kan rule closure */
  /* IVAL: the join of CONJ_COUNT conjunctions, in a canonical order, with
     no conjunction that contains another. i0 has no conjunction; i1 has
     one empty conjunction. */
  const IConj *conj;
  uint32_t conj_count;
};

typedef struct {
  const char *name;
  /* In the context of the family parameters and the earlier point fields
    : index 0 is the field before this one. */
  const Core *type;
  int recursive;      /* the field type is the family itself */
  int fun;            /* strictly positive function field (b1 : B1) -> ... -> F params idx */
  uint32_t fun_arity; /* number of leading Pi binders when fun is 1 */
  int dependent;      /* the field type uses an earlier point field */
  int over_recursive; /* the field type uses an earlier recursive field */
  /* A path field `Path F x y`: x and y are the earlier
     recursive fields ENDS[0] and ENDS[1]. The fold gives it the type
     `Path RES x' y'`. */
  int path;
  uint32_t ends[2];
  int has_sort;       /* 1 when sort holds the precomputed field sort */
  uint32_t sort;      /* precomputed family index of the field when has_sort is 1 */
} FieldInfo;

typedef struct {
  const char *name;
  uint32_t family;
  const FieldInfo *fields;
  uint32_t field_count; /* the point fields only */
  /* A path constructor: 1 or 2 interval fields after the
     point fields, and the boundary, an OP_SYSTEM core over the
     parameters, the point fields and the interval fields. A point
     constructor has 0 and NULL. */
  uint32_t interval_count;
  const Core *boundary;
  /* The result indices: one core for each index of the family, in the
     context of the parameters and the point fields. NULL for a uniform
     family. */
  const Core *const *result;
} CtorInfo;

/* A domain family. Its constructors are ctors[first_ctor ...]. A family
   with one constructor has one projection for each field. */
typedef struct {
  const char *name;
  const Core *const *param_types;
  uint32_t param_count;
  uint32_t first_ctor;
  uint32_t ctor_count;
  uint64_t universe; /* the largest universe of a constructor field */
  Origin origin;
  /* The index telescope: index_count cores, index k in the context of
     the parameters and the indices before it. 0 for a uniform family. */
  const Core *const *index_types;
  uint32_t index_count;
  /* The block: the families block_first up to block_first +
     block_count. A family outside a block is a block of one. */
  uint32_t block_first;
  uint32_t block_count;
  int is_cocell_pos;
  const char *cocell_name;
} FamilyInfo;

typedef struct {
  const char *name;
  Origin origin;
  const Core *body;
  const Core *annotation; /* retain references lost on normalization */
  int reflexivity; /* the body is generated from the path endpoints */
  const Value *type;
  const Value *value; /* computed when first used */
  uint64_t task_params; /* bit i set when leading parameter i feeds Task/done */
  uint8_t task_params_many;
} DefInfo;

/* A recorded read distinguishes a syntactic reference from a use of its
   value. The checker supplies a narrower obligation only at a rule with
   an independent replay procedure. */
enum {
  USE_REFERENCE = 1,
  USE_CONVERSION = 2,
  USE_ENDPOINT = 4,
  USE_ARITHMETIC = 8,
  USE_ANNOTATION = 16
};

/* The checked program and the evaluation state. No global state: every
   function gets this context. */
typedef struct Machine {
  Arena *arena;
  Diag *diag;
  const char *def; /* the current definition, for diagnostics */
  DefInfo *defs;
  uint32_t def_count;
  uint32_t def_cap;
  FamilyInfo *families;
  uint32_t family_count;
  uint32_t family_cap;
  CtorInfo *ctors;
  uint32_t ctor_count;
  uint32_t ctor_cap;
  unsigned char *reads; /* optional, def_cap entries during admission */
  uint32_t *read_order;
  uint32_t read_count;
  unsigned char *family_reads; /* optional, family_cap entries during admission */
  uint32_t *family_read_order;
  uint32_t family_read_count;
  unsigned char reading;
  unsigned in_def;
  unsigned speculative;
  uint32_t checked_program;
  /* Completed source defs only. Admission attempts have a separate count. */
  uint32_t typed_program;
  uint32_t laws_discharged;
  unsigned depth;
  int specializing; /* Set only while lowering a checked executable. */
  uint64_t fuel;
  uint32_t fresh; /* the count of fresh levels for the Kan head test */
  /* Each Glue that a true key reduced, newest first. transp at Glue reads
     them to get A, phi and sys at an end. */
  const struct GlueRec *glue_recs;
} Machine;

/* One Glue that a true key reduced. OUT is the result, a fresh copy of the
   branch type T, so that its pointer is unique. RAW is the OP_GLUE value. */
typedef struct GlueRec {
  const Value *out;
  const Value *raw;
  const struct GlueRec *next;
} GlueRec;

static inline void machine_read_def(Machine *m, uint32_t d, unsigned char role) {
  if (!m->reads || d >= m->def_cap)
    return;
  if (!m->reads[d])
    m->read_order[m->read_count++] = d;
  m->reads[d] |= role;
}

static inline void machine_read_family(Machine *m, uint32_t f) {
  if (!m->family_reads || f >= m->family_cap)
    return;
  if (!m->family_reads[f])
    m->family_read_order[m->family_read_count++] = f;
  m->family_reads[f] |= USE_REFERENCE;
}

/* Each function returns NULL (or 0) after a diagnostic. A NULL input gives a
   NULL result, so a caller can test once at the end. */
const Value *val_nat(Machine *m, uint64_t n);
const Value *val_var(Machine *m, uint32_t level);
/* The interval variable at LEVEL. */
const Value *val_ivar(Machine *m, uint32_t level);
/* i0 when SIDE is 0, else i1. */
const Value *val_iend(Machine *m, int side);
/* 1 when V is the interval value i0 (SIDE 0) or i1 (SIDE 1). */
int ival_is_end(const Value *v, int side);
/* The face normal form of PHI: each conjunction that holds a
   literal and its negation goes, as the face of such a conjunction is
   empty. Face equality is then interval value equality. */
const Value *face_norm(Machine *m, const Value *phi);
/* The face normal form of A \/ B and of A /\ B. */
const Value *face_join(Machine *m, const Value *a, const Value *b);
const Value *face_meet(Machine *m, const Value *a, const Value *b);
/* The face map: R with the interval variable at LEVEL set to the end SIDE. */
const Value *ival_face(Machine *m, const Value *r, uint32_t level, int side);
/* The face map of the conjunction C on each interval value of ENV. The
   checker context binds only variables, so this is the act of C on the
   context. Returns 0 after a diagnostic. */
int env_face(Machine *m, const Env *env, const IConj *c, const Env **out);
const Value *val_face(Machine *m, const Value *v, const IConj *c);
/* P @ R. A and B are the ends of P (NULL only in a value that conversion
   alone reads). A neutral P at i0 gives A, at i1 gives B. */
const Value *path_apply(Machine *m, const Value *p, const Value *r, const Value *a, const Value *b);
/* Endpoint SIDE (0 or 1) of a VAL_PATHP value, forcing lazily on first read. */
const Value *pathp_end(Machine *m, const Value *v, uint32_t side);
const Value *val_univ(Machine *m, uint64_t level);
const Value *val_op(Machine *m, ValKind kind, Op op, uint32_t inst, uint32_t field, const Value *const *args, uint32_t argc);
const Value *val_make(Machine *m, Op op, uint32_t inst, uint32_t argc, const Value *a, const Value *b, const Value *c);
/* The constructor INST at the arguments A: a path constructor
   at a true face of its boundary is the branch. */
const Value *val_ctor(Machine *m, uint32_t inst, const Value *const *a, uint32_t n);
/* A non-dependent function type. */
const Value *val_arrow(Machine *m, const Value *dom, const Value *cod);
const Value *val_closure(Machine *m, ValKind kind, const char *name, const Value *dom, const Env *env, const Core *body);
int val_is(const Value *v, Op op);
const Env *env_push(Machine *m, const Env *env, const Value *value);
const Env *env_defer(Machine *m, const Env *into, const Env *scope, const Core *term);
const Value *def_value(Machine *m, uint32_t index);
const Value *eval_core(Machine *m, const Env *env, const Core *core);
const Value *apply_value(Machine *m, const Value *fn, const Value *arg);
/* The body of a LAM, PI, SIGMA, PLAM or PATHP value at ARG. */
const Value *closure_apply(Machine *m, const Value *binder, const Value *arg);
const Value *apply_term_lazy(Machine *m, const Value *binder, const Env *env, const Core *term);
/* 1 when A and B have the same normal form. LEVEL is the next free level. */
int conv_values(Machine *m, uint32_t level, const Value *a, const Value *b);
const Core *quote_value(Machine *m, uint32_t level, const Value *v);
/* Writes V in the surface syntax. NAMES gives the names of the levels below
   NAME_COUNT. */
int value_print(Machine *m, const char *const *names, uint32_t name_count, const Value *v, char *buf, size_t cap);
int value_print_output(Machine *m, const Value *v, char *buf, size_t cap);
int value_print_kind(Machine *m, const char *const *names, uint32_t name_count, const Value *v, char *buf, size_t cap, int *unprintable);
const char *op_name(const Machine *m, Op op, uint32_t inst, uint32_t field);
int op_arity_ok(Op op, uint32_t argc);
int op_instance_arity_ok(const Machine *m, Op op, uint32_t inst, uint32_t argc);

#endif
