/* Port of errand-lang src/fmt.c at the revision in PIN. Parley prints
   the parsed terms so inferred arguments and generated names stay private. */
#include <string.h>

#include "fmt.h"
#include "front/front.h"
#include "front/json.h"

#define FMT_BUF_INIT_CAP 256u

typedef enum {
  FMT_L0_TERM = 0,
  FMT_L1_JOIN = 1,
  FMT_L2_MEET = 2,
  FMT_L3_PAPP = 3,
  FMT_L4_APP = 4,
  FMT_L5_ATOM = 5
} FmtLevel;

static int fmt_buf_grow(FmtBuf *b, size_t need) {
  size_t cap = b->cap == 0u ? FMT_BUF_INIT_CAP : b->cap;
  char *grown;
  if (b->failed) return 0;
  if (need > SOURCE_MAX_BYTES) {
    b->failed = FMT_TOO_LARGE;
    return 0;
  }
  if (need <= b->cap) return 1;
  while (cap < need && cap <= SIZE_MAX / 2u) cap *= 2u;
  grown = cap < need ? NULL : arena_alloc(b->arena, cap);
  if (grown == NULL) {
    b->failed = FMT_OOM;
    return 0;
  }
  if (b->len > 0u) memcpy(grown, b->data, b->len);
  b->data = grown;
  b->cap = cap;
  return 1;
}

static void fmt_buf_put(FmtBuf *b, const char *text, size_t len) {
  if (len == 0u || text == NULL) return;
  if (len > SIZE_MAX - b->len) {
    b->failed = FMT_TOO_LARGE;
    return;
  }
  if (!fmt_buf_grow(b, b->len + len)) return;
  memcpy(b->data + b->len, text, len);
  b->len += len;
}

static void fmt_buf_puts(FmtBuf *b, const char *text) {
  if (text != NULL) fmt_buf_put(b, text, strlen(text));
}

static void fmt_buf_u64(FmtBuf *b, uint64_t value) {
  char digits[20];
  size_t at = sizeof digits;
  do {
    at--;
    digits[at] = (char)('0' + (int)(value % 10u));
    value /= 10u;
  } while (value > 0u);
  fmt_buf_put(b, digits + at, sizeof digits - at);
}

/* ---- Structural equality ---- */

static int str_equal(const char *a, const char *b) {
  if (a == NULL || b == NULL) return a == b;
  return strcmp(a, b) == 0;
}

/* The lexer has already decoded the unsigned literal and the Text span. */
static int node_equal(const Term *a, const Term *b) {
  return a->kind == b->kind && str_equal(a->name, b->name) &&
         a->nat == b->nat && a->text.len == b->text.len &&
         (!a->text.len || !memcmp(a->text.data, b->text.data, a->text.len));
}

static int left_spine(TermKind kind) {
  return kind == TERM_APP || kind == TERM_PAPP || kind == TERM_IMEET || kind == TERM_IJOIN;
}

/* The loop follows the long side of each kind: the left side of the 4
   chain kinds, the right side of all other kinds (cells and binders). */
static int fmt_term_equal(const Term *a, const Term *b) {
  const Term *last_a = NULL, *last_b = NULL;
  for (;;) {
    if (a == b) return 1;
    if (!a || !b || !node_equal(a, b)) return 0;
    if (left_spine(a->kind)) {
      if (!fmt_term_equal(a->right, b->right)) return 0;
      a = a->left;
      b = b->left;
    } else {
      /* A grouped binder shares its type. Visit each shared pair once. */
      if ((last_a != a->left || last_b != b->left) &&
          !fmt_term_equal(a->left, b->left)) return 0;
      last_a = a->left;
      last_b = b->left;
      a = a->right;
      b = b->right;
    }
  }
}

static int fields_equal(const Field *a, size_t ac, const Field *b, size_t bc) {
  if (ac != bc) return 0;
  for (size_t i = 0u; i < ac; i++) {
    if (!str_equal(a[i].name, b[i].name)) return 0;
    if (!fmt_term_equal(a[i].type, b[i].type)) return 0;
  }
  return 1;
}

static int ctor_equal(const Ctor *a, const Ctor *b) {
  return str_equal(a->name, b->name) && fields_equal(a->fields, a->field_count, b->fields, b->field_count)
      && fmt_term_equal(a->result, b->result) && fmt_term_equal(a->boundary, b->boundary);
}

/* The parser sets only the fields of the kind, so the compare is by kind. */
static int decl_equal(const Decl *a, const Decl *b) {
  if (a->kind != b->kind || a->origin != b->origin || !str_equal(a->name, b->name)) return 0;
  if (a->is_cell != b->is_cell) return 0;
  if (a->block_first != b->block_first || a->block_count != b->block_count) return 0;
  switch (a->kind) {
    case DECL_DEF:
      return a->is_rec == b->is_rec && fmt_term_equal(a->type, b->type) && fmt_term_equal(a->body, b->body);
    case DECL_AXIOM:
      return fmt_term_equal(a->type, b->type);
    case DECL_FAMILY:
    case DECL_COFAMILY:
      if (!fields_equal(a->params, a->param_count, b->params, b->param_count)) return 0;
      if (!fmt_term_equal(a->index, b->index) || a->ctor_count != b->ctor_count) return 0;
      for (size_t i = 0u; i < a->ctor_count; i++) {
        if (!ctor_equal(&a->ctors[i], &b->ctors[i])) return 0;
      }
      return 1;
  }
  return 0;
}

int fmt_decls_equal(const DeclList *a, const DeclList *b) {
  if (a->count != b->count) return 0;
  for (size_t i = 0u; i < a->count; i++) {
    if (!decl_equal(&a->items[i], &b->items[i])) return 0;
  }
  return 1;
}

/* ---- Terms ---- */

static FmtLevel term_level(TermKind kind) {
  switch (kind) {
    case TERM_LAM:
    case TERM_PI:
    case TERM_BRANCH:
      return FMT_L0_TERM;
    case TERM_IJOIN:
      return FMT_L1_JOIN;
    case TERM_IMEET:
      return FMT_L2_MEET;
    case TERM_PAPP:
      return FMT_L3_PAPP;
    case TERM_APP:
      return FMT_L4_APP;
    case TERM_VAR:
    case TERM_NAT:
    case TERM_TEXT:
    case TERM_UNIV:
    case TERM_SIGMA:
    case TERM_INEG:
    case TERM_LIST:
    case TERM_SYSTEM:
      return FMT_L5_ATOM;
  }
  return FMT_L0_TERM;
}

/* STOP is 1 in the result type of a constructor: there the parser does not
   take `[` as an argument (parser.c stop_bracket), so a List argument takes
   parentheses. Parentheses, binder types, systems and List items reset it.
   DEPTH counts the parser's active enter calls for the output. A canonical
   Sigma or parentheses around a List can increase it. */
static void fmt_term(FmtBuf *out, const Term *t, FmtLevel min_level, int stop, unsigned depth);

/* 1 when the text of T at MIN_LEVEL starts with the `[` of a List literal. */
static int starts_with_list(const Term *t, FmtLevel min_level) {
  while (t != NULL && term_level(t->kind) >= min_level) {
    switch (t->kind) {
      case TERM_LIST:
        return 1;
      case TERM_APP:
        min_level = FMT_L4_APP;
        break;
      case TERM_PAPP:
        min_level = FMT_L3_PAPP;
        break;
      case TERM_IMEET:
        min_level = FMT_L2_MEET;
        break;
      case TERM_IJOIN:
        min_level = FMT_L1_JOIN;
        break;
      case TERM_PI:
        if (t->name != NULL) return 0;
        min_level = FMT_L1_JOIN;
        break;
      case TERM_VAR:
      case TERM_NAT:
      case TERM_TEXT:
      case TERM_LAM:
      case TERM_SIGMA:
      case TERM_UNIV:
      case TERM_INEG:
      case TERM_SYSTEM:
      case TERM_BRANCH:
        return 0;
    }
    t = t->left;
  }
  return 0;
}

static void fmt_parens(FmtBuf *out, const Term *t, unsigned depth) {
  fmt_buf_put(out, "(", 1u);
  fmt_term(out, t, FMT_L0_TERM, 0, depth + 1);
  fmt_buf_put(out, ")", 1u);
}

static void fmt_text(FmtBuf *out, TextSpan s) {
  size_t n = json_quoted_len(s.data, s.len);
  if (!fmt_buf_grow(out, out->len + n)) return;
  json_quote(s.data, s.len, out->data + out->len);
  out->len += n;
}

/* `(x y : T)`: T and the nodes after it of the same kind that have a name
   and an equal type. Returns the term after the group. */
static const Term *fmt_group(FmtBuf *out, const Term *t, unsigned depth) {
  TermKind kind = t->kind;
  const Term *type = t->left;
  fmt_buf_put(out, "(", 1u);
  fmt_buf_puts(out, t->name);
  t = t->right;
  while (t != NULL && t->kind == kind && t->name != NULL && t->left != NULL && fmt_term_equal(t->left, type)) {
    fmt_buf_put(out, " ", 1u);
    fmt_buf_puts(out, t->name);
    t = t->right;
  }
  fmt_buf_puts(out, " : ");
  fmt_term(out, type, FMT_L0_TERM, 0, depth + 1);
  fmt_buf_put(out, ")", 1u);
  return t;
}

static void fmt_branch(FmtBuf *out, const Term *branch, unsigned depth) {
  fmt_term(out, branch->left, FMT_L1_JOIN, 0, depth);
  fmt_buf_puts(out, " -> ");
  fmt_term(out, branch->right, FMT_L0_TERM, 0, depth + 1);
}

/* parse_cells enters one additional level for each comma. */
static void fmt_system(FmtBuf *out, const Term *sys, unsigned depth) {
  int first = 1;
  if (sys == NULL || sys->kind != TERM_SYSTEM || sys->left == NULL) {
    fmt_buf_puts(out, "[]");
    return;
  }
  fmt_buf_puts(out, "[ ");
  for (; sys != NULL && sys->kind == TERM_SYSTEM && sys->left != NULL && !out->failed; sys = sys->right) {
    if (!first) fmt_buf_puts(out, ", ");
    first = 0;
    fmt_branch(out, sys->left, depth++);
  }
  fmt_buf_puts(out, " ]");
}

/* `[a, b, c]`, or `[]`. An item is a `fun`, a binder type or a join-level
   term (parser.c parse_list_item). */
static void fmt_list(FmtBuf *out, const Term *list, unsigned depth) {
  int first = 1;
  fmt_buf_put(out, "[", 1u);
  for (; list != NULL && list->kind == TERM_LIST && list->left != NULL && !out->failed; list = list->right) {
    const Term *item = list->left;
    int open = item->kind == TERM_LAM || (item->kind == TERM_PI && item->name != NULL);
    if (!first) fmt_buf_puts(out, ", ");
    first = 0;
    fmt_term(out, item, open ? FMT_L0_TERM : FMT_L1_JOIN, 0, depth + 1);
  }
  fmt_buf_put(out, "]", 1u);
}

/* A left-associative chain of one kind: the head, then each right operand
   one level above the chain. The loop does not recurse on the left spine. */
static void fmt_chain(FmtBuf *out, const Term *t, FmtLevel lvl, int stop, unsigned depth) {
  TermKind kind = t->kind;
  const char *sep = kind == TERM_APP ? " " : kind == TERM_PAPP ? " @ " : kind == TERM_IMEET ? " /\\ " : " \\/ ";
  const Term **nodes;
  const Term *head;
  size_t n = 0u;
  for (head = t; head != NULL && head->kind == kind; head = head->left) n++;
  nodes = arena_alloc(out->arena, n * sizeof *nodes);
  if (!nodes) {
    out->failed = FMT_OOM;
    return;
  }
  head = t;
  for (size_t i = n; i > 0u; i--) {
    nodes[i - 1u] = head;
    head = head->left;
  }
  fmt_term(out, head, lvl, stop, depth);
  for (size_t i = 0u; i < n && !out->failed; i++) {
    const Term *arg = nodes[i]->right;
    fmt_buf_puts(out, sep);
    if (stop && kind == TERM_APP && arg != NULL && arg->kind == TERM_LIST)
      fmt_parens(out, arg, depth);
    else
      fmt_term(out, arg, (FmtLevel)(lvl + 1), stop, depth);
  }
}

static void fmt_term(FmtBuf *out, const Term *t, FmtLevel min_level, int stop, unsigned depth) {
  while (t != NULL && !out->failed) {
    if (depth > PARSE_MAX_DEPTH) {
      out->failed = FMT_TOO_DEEP;
      return;
    }
    FmtLevel lvl = term_level(t->kind);
    if (lvl < min_level) {
      fmt_parens(out, t, depth);
      return;
    }
    switch (t->kind) {
      case TERM_VAR:
        fmt_buf_puts(out, t->name);
        return;
      case TERM_NAT:
        fmt_buf_u64(out, t->nat);
        return;
      case TERM_TEXT:
        fmt_text(out, t->text);
        return;
      case TERM_UNIV:
        fmt_buf_puts(out, "Type ");
        fmt_buf_u64(out, t->nat);
        return;
      case TERM_INEG:
        fmt_buf_put(out, "~", 1u);
        ++depth;
        t = t->left;
        min_level = FMT_L5_ATOM;
        continue;
      case TERM_APP:
      case TERM_PAPP:
      case TERM_IMEET:
      case TERM_IJOIN:
        fmt_chain(out, t, lvl, stop, depth);
        return;
      case TERM_LIST:
        fmt_list(out, t, depth);
        return;
      case TERM_SYSTEM:
        fmt_system(out, t, depth);
        return;
      case TERM_BRANCH:
        fmt_branch(out, t, depth);
        return;
      case TERM_SIGMA:
        /* Sigma consumes an atom as its body. */
        fmt_buf_puts(out, "Sigma ");
        ++depth;
        t = fmt_group(out, t, depth);
        fmt_buf_put(out, " ", 1u);
        min_level = FMT_L5_ATOM;
        continue;
      case TERM_PI:
        if (t->name == NULL) {
          fmt_term(out, t->left, FMT_L1_JOIN, stop, depth);
          t = t->right;
        } else {
          t = fmt_group(out, t, depth);
        }
        fmt_buf_puts(out, " -> ");
        ++depth;
        min_level = FMT_L0_TERM;
        continue;
      case TERM_LAM:
        /* Curried heads merge: `fun x (y z : A) => body`. */
        fmt_buf_puts(out, "fun");
        while (t != NULL && t->kind == TERM_LAM) {
          fmt_buf_put(out, " ", 1u);
          if (t->left == NULL) {
            fmt_buf_puts(out, t->name);
            t = t->right;
          } else {
            t = fmt_group(out, t, depth);
          }
          if (++depth > PARSE_MAX_DEPTH) {
            out->failed = FMT_TOO_DEEP;
            return;
          }
        }
        fmt_buf_puts(out, " => ");
        if (t != NULL && t->kind == TERM_SYSTEM) {
          fmt_system(out, t, depth);
          return;
        }
        ++depth;
        /* After `=>` a `[` starts a system, so a List takes parentheses. */
        if (starts_with_list(t, FMT_L0_TERM)) {
          fmt_parens(out, t, depth);
          return;
        }
        min_level = FMT_L0_TERM;
        continue;
    }
    return;
  }
}

/* ---- Declarations ---- */

/* Print adjacent fields of equal type as a single group. */
static void fmt_fields(FmtBuf *out, const Field *fields, size_t count) {
  size_t i = 0u;
  while (i < count && !out->failed) {
    const Term *type = fields[i].type;
    fmt_buf_puts(out, " (");
    fmt_buf_puts(out, fields[i].name);
    i++;
    while (i < count && fmt_term_equal(fields[i].type, type)) {
      fmt_buf_put(out, " ", 1u);
      fmt_buf_puts(out, fields[i].name);
      i++;
    }
    fmt_buf_puts(out, " : ");
    fmt_term(out, type, FMT_L0_TERM, 0, 1);
    fmt_buf_put(out, ")", 1u);
  }
}

static void fmt_family(FmtBuf *out, const Decl *d) {
  fmt_buf_puts(out, d->kind == DECL_COFAMILY ? "cocell " : d->is_cell ? "cell " : "family ");
  fmt_buf_puts(out, d->name);
  fmt_fields(out, d->params, d->param_count);
  if (d->index != NULL) {
    fmt_buf_puts(out, " : ");
    fmt_term(out, d->index, FMT_L0_TERM, 0, 1);
  }
  fmt_buf_puts(out, " :=");
  for (size_t i = 0u; i < d->ctor_count && !out->failed; i++) {
    const Ctor *c = &d->ctors[i];
    fmt_buf_puts(out, i == 0u ? " " : " | ");
    fmt_buf_puts(out, c->name);
    fmt_fields(out, c->fields, c->field_count);
    if (c->result != NULL) {
      fmt_buf_puts(out, " : ");
      fmt_term(out, c->result, FMT_L0_TERM, 1, 1);
    }
    if (c->boundary != NULL) {
      fmt_buf_put(out, " ", 1u);
      fmt_system(out, c->boundary, 0);
    }
  }
}

static void fmt_decl(FmtBuf *out, const Decl *d) {
  switch (d->kind) {
    case DECL_DEF:
      fmt_buf_puts(out, "def ");
      if (d->is_rec) fmt_buf_puts(out, "rec ");
      fmt_buf_puts(out, d->name);
      if (d->type) {
        fmt_buf_puts(out, " : ");
        fmt_term(out, d->type, FMT_L0_TERM, 0, 1);
      }
      fmt_buf_puts(out, " := ");
      fmt_term(out, d->body, FMT_L0_TERM, 0, 1);
      return;
    case DECL_AXIOM:
      fmt_buf_puts(out, "axiom ");
      fmt_buf_puts(out, d->name);
      fmt_buf_puts(out, " : ");
      fmt_term(out, d->type, FMT_L0_TERM, 0, 1);
      return;
    case DECL_FAMILY:
    case DECL_COFAMILY:
      fmt_family(out, d);
      return;
  }
}

/* ---- Layout with the comments and the blank lines ---- */

typedef struct {
  FmtBuf *out;
  int first; /* 1 until the first line is printed */
  int blank; /* 1 when the source has a blank line before the next line */
} Layout;

/* Starts one top-level line: one blank line goes out where the source has
   one or more, but not at the start of the file. */
static void layout_line(Layout *l) {
  if (l->blank && !l->first) fmt_buf_put(l->out, "\n", 1u);
  l->blank = 0;
  l->first = 0;
}

static void layout_comment(Layout *l, const Trivia *c) {
  layout_line(l);
  fmt_buf_put(l->out, c->text, c->len);
  fmt_buf_put(l->out, "\n", 1u);
}

/* The index of the token at the position of D, from FROM. */
static size_t decl_token(const TokenList *toks, size_t count, size_t from, const Decl *d) {
  while (from < count && !(toks->items[from].line == d->line && toks->items[from].col == d->col)) from++;
  return from;
}

/* A comment block before a declaration stays before it. A comment inside a
   declaration, or after its last token on the same line, moves before the
   declaration; a blank line inside a declaration is dropped. The comments
   after the last declaration stay at the end. */
static void fmt_layout(const DeclList *list, const TokenList *toks, const TriviaList *trivia, FmtBuf *out) {
  size_t count = toks->count > 0u ? toks->count - 1u : 0u; /* without TOK_EOF */
  size_t next = list->count > 0u ? decl_token(toks, count, 0u, &list->items[0]) : count;
  size_t q = 0u;
  Layout l = {out, 1, 0};
  for (size_t i = 0u; i < list->count && !out->failed; i++) {
    size_t start = next;
    size_t end = i + 1u < list->count ? decl_token(toks, count, start, &list->items[i + 1u]) : count;
    next = end;
    for (; q < trivia->count && trivia->items[q].tok_index <= start; q++) {
      const Trivia *c = &trivia->items[q];
      if (c->kind == TRIVIA_BLANK)
        l.blank = 1;
      else
        layout_comment(&l, c);
    }
    for (; q < trivia->count; q++) {
      const Trivia *c = &trivia->items[q];
      int same_line = c->tok_index == end && end > 0u && c->kind == TRIVIA_COMMENT && c->line == toks->items[end - 1u].line;
      if (c->tok_index >= end && !same_line) break;
      if (c->kind == TRIVIA_COMMENT) layout_comment(&l, c);
    }
    layout_line(&l);
    fmt_decl(out, &list->items[i]);
    fmt_buf_put(out, "\n", 1u);
  }
  for (; q < trivia->count && !out->failed; q++) {
    const Trivia *c = &trivia->items[q];
    if (c->kind == TRIVIA_BLANK)
      l.blank = 1;
    else
      layout_comment(&l, c);
  }
}

int fmt_source(Arena *arena, const char *source, const char *text, size_t len,
               FmtBuf *out, Diag *diag) {
  TokenList toks = {NULL, 0u};
  TriviaList trivia = {NULL, 0u};
  DeclList list = {NULL, 0u, 0u};
  *out = (FmtBuf){.arena = arena};
  if (!lex_source_trivia(arena, source, text, len, &toks, &trivia, diag)) return 0;
  if (!parse_source(arena, source, ORIGIN_PROGRAM, &toks, &list, diag)) return 0;
  fmt_layout(&list, &toks, &trivia, out);
  if (out->failed == FMT_TOO_DEEP)
    return diag_fail(diag, "FMT_DEPTH", NULL, "%s: canonical term exceeds %d levels", source, PARSE_MAX_DEPTH);
  if (out->failed == FMT_TOO_LARGE)
    return diag_fail(diag, "FMT_SIZE", NULL, "%s: canonical text exceeds %zu bytes", source, SOURCE_MAX_BYTES);
  if (out->failed)
    return diag_fail(diag, "OOM", NULL, "%s: no memory for the canonical text", source);
  return 1;
}
