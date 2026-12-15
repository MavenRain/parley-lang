/* The syntax tree. Terms and types share one syntax. */
#ifndef LANG_FRONT_AST_H
#define LANG_FRONT_AST_H

#include <stddef.h>
#include <stdint.h>
#include "front/text.h"

typedef enum {
  TERM_VAR,   /* name */
  TERM_NAT,   /* checked unsigned decimal literal */
  TERM_TEXT,  /* validated UTF-8, length in bytes */
  TERM_APP,   /* left applied to right */
  TERM_LAM,   /* fun (name : left) => right; left is NULL for a bare binder */
  TERM_PI,    /* (name : left) -> right; name is NULL for left -> right */
  TERM_SIGMA, /* Sigma (name : left) right, or (name : left) * right */
  TERM_UNIV,  /* Type nat */
  TERM_PAPP,  /* left @ right: a path applied to an interval term */
  TERM_INEG,  /* ~left */
  TERM_IMEET, /* left /\ right */
  TERM_IJOIN, /* left \/ right */
  /* [ k1 -> t1, ... ]: a list of TERM_SYSTEM cells. Left is a TERM_BRANCH
     (NULL in the cell of `[ ]`), right the next cell or NULL. Only the
     body of a `fun` can be a system (the tube of hcomp). */
  /* [a, b, c] or []: a list of TERM_LIST cells. Left is an item (NULL for
     []), right the next cell or NULL. */
  TERM_LIST,
  TERM_SYSTEM,
  TERM_BRANCH /* left -> right: left the key, right the branch */
} TermKind;

typedef struct Term Term;
struct Term {
  TermKind kind;
  int line;
  int col;
  const char *name;
  uint64_t nat;
  TextSpan text;
  const Term *left;
  const Term *right;
};

/* A named field of a constructor, or a parameter of a family. */
typedef struct {
  const char *name;
  const Term *type;
  int line;
  int col;
} Field;

typedef struct {
  const char *name;
  const Field *fields;
  size_t field_count;
  /* The result `: F params indices` after the fields of a constructor of an
     indexed family, or NULL. */
  const Term *result;
  /* The boundary `[ k1 -> t1, ... ]` of a path constructor (a TERM_SYSTEM
     list), or NULL. */
  const Term *boundary;
  int line;
  int col;
} Ctor;

typedef enum {
  DECL_DEF,    /* def [rec] name [: type] := body */
  DECL_AXIOM,  /* axiom name : type */
  DECL_FAMILY, /* family name params [: index] := ctor | ... [and ...] */
  DECL_COFAMILY /* cofamily name params := corec field*: elaborated */
} DeclKind;

typedef enum {
  ORIGIN_DOMAIN,
  ORIGIN_PROGRAM
} Origin;

typedef struct {
  DeclKind kind;
  Origin origin;
  int is_rec;
  int is_cell; /* explicit cell declaration, distinct from a kit family */
  int line;
  int col;
  const char *name;
  const Term *type;
  const Term *body;
  const Field *params;
  size_t param_count;
  const Ctor *ctors;
  size_t ctor_count;
  /* The index telescope `: T1 -> ... -> Type 0` of a family, or NULL
     for a uniform family. */
  const Term *index;
  /* The block of the declaration: the list position of its first sort
     and the number of sorts. A declaration outside a block is a block of
     one. */
  size_t block_first;
  size_t block_count;
} Decl;

/* Domain declarations come first, then the program. */
typedef struct {
  Decl *items;
  size_t count;
  size_t cap;
} DeclList;

#endif
