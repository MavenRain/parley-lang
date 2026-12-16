/* Adapted from errand-lang src/db/tree.c. See docs/STORAGE.md. The tag
 * values are fixed here, not the CoreKind or Op ordinals, so that a new
 * enum member does not change a hash. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>

#include "db/internal.h"
#include "front/data.h"
#include "ir.h"

enum {
  TREE_TAG_NONE = 0x00,
  TREE_TAG_VAR = 0x01,
  TREE_TAG_DEF = 0x02,
  TREE_TAG_ITEM = 0x03,
  TREE_TAG_NAT = 0x04,
  TREE_TAG_UNIV = 0x05,
  TREE_TAG_LAM = 0x06,
  TREE_TAG_PI = 0x07,
  TREE_TAG_SIGMA = 0x08,
  TREE_TAG_APP = 0x09,
  TREE_TAG_OP = 0x0a,
  TREE_TAG_PLAM = 0x0b,
  TREE_TAG_PAPP = 0x0c,
  TREE_TAG_PATHP = 0x0d,
  TREE_TAG_IZERO = 0x0e,
  TREE_TAG_IONE = 0x0f,
  TREE_TAG_INEG = 0x10,
  TREE_TAG_IMEET = 0x11,
  TREE_TAG_IJOIN = 0x12,
  TREE_TAG_TEXT = 0x13
};

typedef struct {
  Byte *bytes;
  size_t len, cap;
  int failed;
} TreeBuf;

static void tree_buf_init(TreeBuf *buf) {
  buf->bytes = NULL;
  buf->len = 0;
  buf->cap = 0;
  buf->failed = 0;
}

static void tree_buf_free(TreeBuf *buf) {
  free(buf->bytes);
  tree_buf_init(buf);
}

/* Gives 1 when BUF has room for N more bytes. */
static int tree_grow(TreeBuf *buf, size_t n) {
  if (n > DB_BYTES - buf->len) return 0;
  size_t cap = buf->cap == 0 ? 256u : buf->cap;
  unsigned char *grown;
  while (cap - buf->len < n) {
    if (cap > SIZE_MAX / 2u) return 0;
    cap *= 2u;
  }
  grown = realloc(buf->bytes, cap);
  if (grown == NULL) return 0;
  buf->bytes = grown;
  buf->cap = cap;
  return 1;
}

static void tree_put(TreeBuf *buf, const void *src, size_t n) {
  if (buf->failed || n == 0) return;
  if (n > buf->cap - buf->len && !tree_grow(buf, n)) {
    buf->failed = 1;
    return;
  }
  memcpy(buf->bytes + buf->len, src, n);
  buf->len += n;
}

static void tree_byte(TreeBuf *buf, unsigned value) {
  unsigned char b = (unsigned char)value;
  tree_put(buf, &b, 1);
}

static void tree_leb(TreeBuf *buf, uint64_t value) {
  unsigned char b[10];
  size_t n = 0;
  do {
    b[n] = (unsigned char)(value & 0x7fu);
    value >>= 7;
    if (value != 0) b[n] |= 0x80u;
    n++;
  } while (value != 0);
  tree_put(buf, b, n);
}

static void tree_be64(TreeBuf *buf, uint64_t value) {
  unsigned char b[8];
  unsigned i;
  for (i = 0; i < 8u; i++)
    b[i] = (unsigned char)(value >> (56u - 8u * i));
  tree_put(buf, b, 8);
}

static int hash_leb(EVP_MD_CTX *ctx, uint64_t value) {
  unsigned char b[10];
  size_t n = 0;
  do {
    b[n] = (unsigned char)(value & 0x7fu);
    value >>= 7;
    if (value != 0) b[n] |= 0x80u;
    n++;
  } while (value != 0);
  return EVP_DigestUpdate(ctx, b, n);
}

/* The same framed input is used for the timing probe and the store. */
int hash_def(Blob core, Blob type, Key *key) {
  static const Byte domain[] = "parley.def\0\1";
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  unsigned n = 0;
  int ok = ctx != NULL && EVP_DigestInit_ex(ctx, EVP_sha384(), NULL) &&
           EVP_DigestUpdate(ctx, domain, sizeof domain - 1) &&
           hash_leb(ctx, core.len) &&
           (!core.len || (core.data && EVP_DigestUpdate(ctx, core.data, core.len))) &&
           hash_leb(ctx, type.len) &&
           (!type.len || (type.data && EVP_DigestUpdate(ctx, type.data, type.len))) &&
           EVP_DigestFinal_ex(ctx, key->bytes, &n) && n == DB_KEY_BYTES;
  EVP_MD_CTX_free(ctx);
  return ok;
}

/* Ordinals within these tables are part of version 1. Extending the C
   enums does not renumber an on-disk operation. */
static const Byte tags[] = {
  [CORE_VAR] = TREE_TAG_VAR, [CORE_GLOBAL] = TREE_TAG_DEF,
  [CORE_NAT] = TREE_TAG_NAT, [CORE_UNIV] = TREE_TAG_UNIV,
  [CORE_LAM] = TREE_TAG_LAM, [CORE_PI] = TREE_TAG_PI, [CORE_SIGMA] = TREE_TAG_SIGMA,
  [CORE_APP] = TREE_TAG_APP, [CORE_OP] = TREE_TAG_OP, [CORE_PLAM] = TREE_TAG_PLAM,
  [CORE_PAPP] = TREE_TAG_PAPP, [CORE_PATHP] = TREE_TAG_PATHP,
  [CORE_IZERO] = TREE_TAG_IZERO, [CORE_IONE] = TREE_TAG_IONE,
  [CORE_INEG] = TREE_TAG_INEG, [CORE_IMEET] = TREE_TAG_IMEET, [CORE_IJOIN] = TREE_TAG_IJOIN,
  [CORE_TEXT] = TREE_TAG_TEXT
};

static const Op operations[] = {
  OP_NAT, OP_FLAG, OP_UNIT, OP_PROD, OP_SUM, OP_OPTION, OP_LIST, OP_FAMILY,
  OP_UNIT_VAL, OP_FLAG_YES, OP_FLAG_NO, OP_PAIR, OP_INL, OP_INR, OP_NONE, OP_SOME,
  OP_NIL, OP_CONS, OP_PACK, OP_CTOR, OP_FIRST, OP_SECOND, OP_EITHER, OP_OPTION_ELIM,
  OP_ELIM, OP_PURE, OP_MAP, OP_BIND, OP_FOLD_NAT, OP_FOLD_LIST, OP_FOLD_FAMILY,
  OP_UNFOLD, OP_FILTER, OP_WITNESS, OP_PAYLOAD, OP_NAT_ADD, OP_NAT_SUB, OP_NAT_EQ,
  OP_NAT_LE, OP_FLAG_IF, OP_NAT_DIV, OP_NAT_MOD, OP_PROJ, OP_INTERVAL, OP_TRANSP,
  OP_SYSTEM, OP_HCOMP, OP_FIN, OP_FIN_ADD, OP_FIN_NEG, OP_FIN_CASE, OP_GLUE,
  OP_GLUE_ELEM, OP_UNGLUE, OP_NONZERO, OP_NONZERO_OF, OP_NONZERO_VALUE, OP_ADD_FITS,
  OP_MUL_FITS, OP_FITS, OP_ADD_FITS_OF, OP_MUL_FITS_OF, OP_NAT_MUL, OP_FIN_VALUE,
  OP_TEXT, OP_APPEND, OP_LENGTH, OP_COMPARE, OP_DECODE,
  OP_TASK, OP_DONE, OP_THEN, OP_BOTH, OP_RACE, OP_WATCH, OP_TASK_CELL,
  OP_DIALOG, OP_DIALOG_INTRO, OP_STEP, OP_CONVERSE, OP_WATCH_DIALOG
};

typedef struct {
  Store *s;
  Node *node;
  Link *link;
  Blob in, names;
  TreeBuf out, labels, slots;
  int read, failed, guard, in_type, in_premises, dialog;
  uint32_t def_limit;
  unsigned depth;
} Codec;

static void bad(Codec *c) {
  c->failed = 1;
  db_error(c->s, c->read ? "DB_CORRUPT" : "DB_ENCODING", "invalid canonical declaration");
}

static const Byte *take(Codec *c, Blob *b, size_t n) {
  if (c->failed || n > b->len) {
    bad(c);
    return NULL;
  }
  const Byte *p = b->data;
  b->data += n;
  b->len -= n;
  return p;
}

static unsigned byte(Codec *c, unsigned v) {
  if (c->read) {
    const Byte *p = take(c, &c->in, 1);
    return p ? *p : 0;
  }
  tree_byte(&c->out, v);
  return v;
}

static int flag(Codec *c, int v) {
  unsigned b = byte(c, v ? 1u : 0u);
  if (b > 1u) {
    bad(c);
    return 0;
  }
  return (int)b;
}

/* Reject overlong as well as truncated representations. */
static uint32_t get_count(Codec *c, Blob *b, uint32_t max) {
  uint64_t v = 0;
  for (unsigned k = 0; k < 35; k += 7) {
    const Byte *p = take(c, b, 1);
    if (!p) return 0;
    v |= (uint64_t)(*p & 127u) << k;
    if (*p < 128) {
      if (v > max || (k && !*p)) break;
      return (uint32_t)v;
    }
  }
  bad(c);
  return 0;
}

static uint32_t count(Codec *c, uint32_t v) {
  if (c->read) return get_count(c, &c->in, DB_LIMIT);
  if (v > DB_LIMIT) bad(c);
  tree_leb(&c->out, v);
  return v;
}

static uint64_t natural(Codec *c, uint64_t v) {
  if (!c->read) {
    tree_be64(&c->out, v);
    return v;
  }
  const Byte *p = take(c, &c->in, 8);
  v = 0;
  if (p) for (unsigned i = 0; i < 8; ++i) v = v * 256 + p[i];
  return v;
}

static const char *symbol(Codec *c, const char *name) {
  if (!c->read) {
    int root = !strcmp(name, c->node->name);
    size_t size = root ? 0 : strlen(name);
    tree_leb(&c->labels, size);
    tree_put(&c->labels, name, size);
    return name;
  }
  uint32_t size = get_count(c, &c->names, SOURCE_MAX_BYTES);
  if (!size) return c->node->name;
  const Byte *p = take(c, &c->names, size);
  if (!p || memchr(p, 0, size)) {
    bad(c);
    return "";
  }
  const char *text = arena_strndup(&c->s->arena, (const char *)p, size);
  if (!text) bad(c);
  return text ? text : "";
}

typedef enum { REF_DEF, REF_FAMILY, REF_CTOR } Ref;

#define READ_MASK 31u
#define SEEN 64u
#define ENCODED 128u

static uint32_t part(Counts a, Ref r) {
  return r == REF_DEF ? a.def : r == REF_CTOR ? a.ctor : a.family;
}

/* The embedded kit has a fixed table per format version. A local member
   of a cell block is bound by its position. All other targets have keys.
   The binding id is in the live link table only. */
static uint32_t reference(Codec *c, Ref r, uint32_t i) {
  Store *s = c->s;
  Node *n = c->node;
  Node **owners = r == REF_DEF ? s->def : r == REF_FAMILY ? s->family : s->ctor;
  uint32_t begin = part(n->start, r), size = part(n->size, r);
  uint32_t limit = r == REF_DEF ? c->def_limit : size;
  if (c->read) {
    unsigned tag = byte(c, 0);
    uint32_t off = count(c, 0);
    if (tag == 0 && off < begin && !owners[off]) return off;
    if (tag == 1 && off < limit) return begin + off;
    if (tag == 2 && c->link) {
      Node *target = c->link->target;
      const Byte *key = take(c, &c->in, DB_KEY_BYTES);
      unsigned role = byte(c, 0);
      if (!key || !target->ready || c->link->in_type != c->in_type ||
          off >= part(target->size, r) ||
          memcmp(key, target->old_key.bytes, DB_KEY_BYTES) ||
          !(role & USE_REFERENCE) || (role & ~READ_MASK) ||
          (r != REF_DEF && role != USE_REFERENCE)) {
        bad(c);
        return 0;
      }
      i = part(target->start, r) + off;
      if (target->changed || target->replay) n->replay |= role;
      c->link->role = role;
      c->link->def = i;
      c->link = c->link->next;
      if (r == REF_DEF) s->uses[i] |= role | (c->in_premises ? 0u : SEEN);
      else if (r == REF_FAMILY && !c->in_premises) s->family_uses[i] |= SEEN;
      else if (r == REF_CTOR && !c->in_premises) s->family_uses[s->m.ctors[i].family] |= SEEN;
      return i;
    }
    bad(c);
    return 0;
  }
  if (i >= begin + limit) {
    bad(c);
    return 0;
  }
  Node *owner = owners[i];
  if (i >= begin) {
    byte(c, 1);
    count(c, i - begin);
  } else if (!owner) {
    byte(c, 0);
    count(c, i);
  } else if (c->guard) {
    tree_leb(&c->slots, (uint64_t)owner->id);
    byte(c, 2);
    count(c, i - part(owner->start, r));
    tree_put(&c->out, owner->key.bytes, DB_KEY_BYTES);
    byte(c, USE_REFERENCE);
  } else {
    Link *l = db_alloc(s, sizeof *l);
    if (!l) {
      bad(c);
      return 0;
    }
    l->target = owner;
    l->def = i;
    l->in_type = c->in_type;
    l->role = USE_REFERENCE | (r == REF_DEF ? s->uses[i] & READ_MASK : 0);
    if (r == REF_DEF) s->uses[i] |= ENCODED;
    else if (r == REF_FAMILY) s->family_uses[i] |= ENCODED;
    else if (r == REF_CTOR) s->family_uses[s->m.ctors[i].family] |= ENCODED;
    if (n->last) n->last->next = l;
    else n->links = l;
    n->last = l;
    byte(c, 2);
    count(c, i - part(owner->start, r));
    tree_put(&c->out, owner->key.bytes, DB_KEY_BYTES);
    byte(c, l->role);
  }
  return i;
}

static const Core *tree(Codec *c, const Core *in, uint32_t level, int optional);

static const Core *const *terms(Codec *c, const Core *const *terms, uint32_t n,
                                uint32_t level, int telescope) {
  if (c->failed || !n) return NULL;
  const Core **list = NULL;
  if (c->read) list = db_alloc(c->s, n * sizeof *list);
  if (c->read ? !list : !terms) {
    bad(c);
    return NULL;
  }
  for (uint32_t i = 0; i < n && !c->failed; ++i) {
    const Core *q = tree(c, c->read ? NULL : terms[i], level, 0);
    if (list) list[i] = q;
    if (telescope) level++;
  }
  return c->read ? list : terms;
}

static int op_shape_ok(const Machine *m, const Core *p) {
  if (((p->op == OP_FAMILY || p->op == OP_FOLD_FAMILY) && p->inst < m->family_count) ||
      (p->op == OP_CTOR && p->inst < m->ctor_count)) {
    if (!op_instance_arity_ok(m, p->op, p->inst, p->argc)) return 0;
  }
  if (p->op == OP_ELIM && p->field > 0 && p->field - 1u < m->family_count) {
    const FamilyInfo *f = &m->families[p->field - 1u];
    if (f->block_count != 1u || p->inst != f->ctor_count) return 0;
  }
  if (p->op == OP_PROJ && p->inst < m->ctor_count) {
    const CtorInfo *ci = &m->ctors[p->inst];
    if (ci->family >= m->family_count ||
        m->families[ci->family].ctor_count != 1u ||
        ci->interval_count != 0u ||
        p->field >= ci->field_count) return 0;
  }
  return 1;
}

static int valid_ops(const Machine *m, const Core *p) {
  if (!p) return 1;
  if (p->kind == CORE_OP && !op_shape_ok(m, p)) return 0;
  if (!valid_ops(m, p->a) || !valid_ops(m, p->b)) return 0;
  for (uint32_t j = 0; j < p->argc; ++j)
    if (!valid_ops(m, p->args[j])) return 0;
  return 1;
}

static int valid_node_ops(const Machine *m, const Node *n) {
  Counts a = n->start;
  for (uint32_t j = 0; j < n->size.family; ++j) {
    const FamilyInfo *f = &m->families[a.family + j];
    for (uint32_t i = 0; i < f->param_count; ++i)
      if (!valid_ops(m, f->param_types[i])) return 0;
    for (uint32_t i = 0; i < f->index_count; ++i)
      if (!valid_ops(m, f->index_types[i])) return 0;
  }
  for (uint32_t j = 0; j < n->size.ctor; ++j) {
    const CtorInfo *ci = &m->ctors[a.ctor + j];
    const FamilyInfo *f = &m->families[ci->family];
    for (uint32_t i = 0; i < ci->field_count; ++i)
      if (!valid_ops(m, ci->fields[i].type)) return 0;
    if (ci->result) {
      for (uint32_t i = 0; i < f->index_count; ++i)
        if (!valid_ops(m, ci->result[i])) return 0;
    }
    if (!valid_ops(m, ci->boundary)) return 0;
  }
  for (uint32_t j = 0; j < n->size.def; ++j) {
    const DefInfo *d = &m->defs[a.def + j];
    if (!valid_ops(m, d->annotation) || !valid_ops(m, d->body) ||
        !valid_ops(m, n->prior_types[j])) return 0;
  }
  return 1;
}

static void operation(Codec *c, Core *p) {
  const unsigned total = sizeof operations / sizeof *operations;
  unsigned tag = 0;
  if (!c->read) while (tag < total && operations[tag] != p->op) ++tag;
  tag = byte(c, tag);
  if (tag >= total) {
    bad(c);
    return;
  }
  p->op = operations[tag];
  if (p->op == OP_FAMILY || p->op == OP_FOLD_FAMILY)
    p->inst = reference(c, REF_FAMILY, p->inst);
  else if (p->op == OP_CTOR || p->op == OP_PROJ)
    p->inst = reference(c, REF_CTOR, p->inst);
  else p->inst = count(c, p->inst);
  if (p->op == OP_ELIM) {
    unsigned family = byte(c, p->field != 0);
    if (family > 1) bad(c);
    if (family) p->field = reference(c, REF_FAMILY, p->field - 1u) + 1u;
  } else p->field = count(c, p->field);
  p->argc = count(c, p->argc);
  if (!op_arity_ok(p->op, p->argc) ||
      (p->op >= OP_TEXT && (p->field ||
        (p->op == OP_TASK_CELL ? p->inst >= TASK_CELL_COUNT : p->inst != 0u))) ||
      ((p->op == OP_FAMILY || p->op == OP_FOLD_FAMILY || p->op == OP_CTOR) && p->field) ||
      (p->op == OP_SYSTEM && p->argc % 2) ||
      (p->op == OP_FIN_CASE && p->argc < 2) ||
      (p->op == OP_ELIM && (p->argc < 3 || p->inst + 2 != p->argc ||
                            (!p->field && p->inst != 1u && p->inst != 2u))) ||
      (p->op == OP_FOLD_FAMILY && p->argc < 2)) bad(c);
  if (c->failed) return;
  /* Validate variable arities and projection legality against all
     checked embedded domain and already-ready dependency cells. */
  if (!op_shape_ok(&c->s->m, p)) bad(c);
}

/* Rebuild readable binder names without making them part of identity.
   value_print chooses a fresh variant of x in the surrounding scope. */
static int mentions(const Core *p, uint32_t index) {
  if (!p) return 0;
  if (p->kind == CORE_VAR) return p->index == index;
  int binds = p->kind == CORE_LAM || p->kind == CORE_PI || p->kind == CORE_SIGMA ||
              p->kind == CORE_PLAM || p->kind == CORE_PATHP;
  if (mentions(p->a, index) || mentions(p->b, index + binds)) return 1;
  for (uint32_t j = 0; j < p->argc; ++j)
    if (mentions(p->args[j], index)) return 1;
  return 0;
}

const char *pi_name(const Core *body) {
  return mentions(body, 0) ? "x" : NULL;
}

static const Core *tree(Codec *c, const Core *in, uint32_t level, int optional) {
  if (c->failed) return NULL;
  if (c->depth >= EVAL_DEPTH_LIMIT) {
    bad(c);
    return NULL;
  }
  unsigned tag = byte(c, in ? tags[in->kind] : TREE_TAG_NONE);
  if (!tag) {
    if (!optional) bad(c);
    return NULL;
  }
  Core local = {0};
  Core *p = &local;
  if (c->read) {
    unsigned k = 0;
    while (k < sizeof tags && tags[k] != tag) ++k;
    if (k == sizeof tags || !(p = db_alloc(c->s, sizeof *p))) {
      bad(c);
      return NULL;
    }
    p->kind = (CoreKind)k;
    p->name = "x";
  } else if (in) local = *in;
  ++c->depth;
  switch (p->kind) {
  case CORE_VAR:
    p->index = count(c, p->index);
    if (p->index >= level) bad(c);
    break;
  case CORE_GLOBAL:
    p->index = reference(c, REF_DEF, p->index);
    break;
  case CORE_TEXT:
    if (c->read) {
      p->text.len = get_count(c, &c->in, TEXT_BYTES_MAX);
      p->text.data = (const char *)take(c, &c->in, p->text.len);
    }
    if (!text_valid(p->text.data, p->text.len)) bad(c);
    else if (!c->read) {
      tree_leb(&c->out, p->text.len);
      if (p->text.len) tree_put(&c->out, p->text.data, p->text.len);
    }
    break;
  case CORE_NAT:
  case CORE_UNIV:
    p->nat = natural(c, p->nat);
    break;
  case CORE_LAM:
  case CORE_PI:
  case CORE_SIGMA:
  case CORE_PLAM:
    p->a = tree(c, p->a, level, p->kind == CORE_LAM || p->kind == CORE_PLAM);
    p->b = tree(c, p->b, level + 1u, 0);
    if (c->read && !c->failed && p->kind == CORE_PI) p->name = pi_name(p->b);
    break;
  case CORE_IMEET:
  case CORE_IJOIN:
  case CORE_APP:
    p->a = tree(c, p->a, level, 0);
    p->b = tree(c, p->b, level, 0);
    break;
  case CORE_OP:
    operation(c, p);
    if (c->read && !c->in_type && (p->op == OP_DIALOG_INTRO || p->op == OP_STEP))
      c->dialog = 1;
    p->args = terms(c, p->args, p->argc, level, 0);
    break;
  case CORE_PATHP:
  case CORE_PAPP:
    if (p->kind == CORE_PAPP) p->a = tree(c, p->a, level, 0);
    p->b = tree(c, p->b, level + (p->kind == CORE_PATHP), 0);
    p->argc = 2;
    p->args = terms(c, p->args, 2, level, 0);
    break;
  case CORE_INEG:
    p->a = tree(c, p->a, level, 0);
    break;
  case CORE_IZERO:
  case CORE_IONE:
    break;
  }
  --c->depth;
  return c->failed ? NULL : c->read ? p : in;
}

static uint32_t item(Codec *c, uint32_t index, uint32_t first, uint32_t total) {
  uint32_t off = count(c, index - first);
  if (off >= total) {
    bad(c);
    return first;
  }
  return first + off;
}

static void family(Codec *c, FamilyInfo *f, uint32_t self) {
  Counts a = c->node->start, n = c->node->size;
  f->origin = ORIGIN_PROGRAM;
  f->name = symbol(c, f->name);
  f->param_count = count(c, f->param_count);
  f->param_types = terms(c, f->param_types, f->param_count, 0, 1);
  f->index_count = count(c, f->index_count);
  f->index_types = terms(c, f->index_types, f->index_count, f->param_count, 1);
  f->ctor_count = count(c, f->ctor_count);
  f->first_ctor = f->ctor_count ? item(c, f->first_ctor, a.ctor, n.ctor) : a.ctor;
  f->universe = natural(c, f->universe);
  f->block_first = item(c, f->block_first, a.family, n.family);
  f->block_count = count(c, f->block_count);
  f->is_cocell_pos = flag(c, f->is_cocell_pos);
  if (!f->ctor_count || f->first_ctor + f->ctor_count > a.ctor + n.ctor ||
      !f->block_count || f->block_first + f->block_count > a.family + n.family ||
      self < f->block_first || self >= f->block_first + f->block_count) bad(c);
}

static void field(Codec *c, const FamilyInfo *f, const FieldInfo *fields, FieldInfo *p,
                  uint32_t j, uint32_t level) {
  p->name = symbol(c, p->name);
  p->type = tree(c, p->type, level, 0);
  p->recursive = flag(c, p->recursive);
  p->fun = flag(c, p->fun);
  p->fun_arity = count(c, p->fun_arity);
  p->dependent = flag(c, p->dependent);
  p->over_recursive = flag(c, p->over_recursive);
  p->path = flag(c, p->path);
  if (p->path) {
    p->ends[0] = count(c, p->ends[0]);
    p->ends[1] = count(c, p->ends[1]);
  }
  p->has_sort = flag(c, p->has_sort);
  if (p->has_sort) p->sort = reference(c, REF_FAMILY, p->sort);
  if (c->read && !c->failed) {
    if (p->recursive + p->fun + p->path > 1) bad(c);
    if (p->path && (!p->type || p->type->kind != CORE_PATHP ||
                    p->ends[0] >= j || p->ends[1] >= j ||
                    !fields[p->ends[0]].recursive || !fields[p->ends[1]].recursive)) bad(c);
    const Core *head = p->type;
    if (!p->fun) {
      if (p->fun_arity) bad(c);
    } else {
      if (!p->fun_arity) bad(c);
      for (uint32_t k = 0; k < p->fun_arity && !c->failed; ++k) {
        if (!head || head->kind != CORE_PI) {
          bad(c);
          break;
        }
        head = head->b;
      }
    }
    if (p->has_sort && (p->sort < f->block_first || p->sort >= f->block_first + f->block_count))
      bad(c);
    if (!c->failed && (p->recursive || p->fun || p->path)) {
      const Core *h = p->path ? p->type->b : head;
      if (!h || h->kind != CORE_OP || h->op != OP_FAMILY ||
          h->inst < f->block_first || h->inst >= f->block_first + f->block_count)
        bad(c);
    }
  }
}

static void constructor(Codec *c, CtorInfo *t, uint32_t self) {
  Node *n = c->node;
  t->name = symbol(c, t->name);
  t->family = item(c, t->family, n->start.family, n->size.family);
  if (c->failed) return;
  FamilyInfo *f = &c->s->m.families[t->family];
  if (c->read && (self < f->first_ctor || self >= f->first_ctor + f->ctor_count)) {
    bad(c);
    return;
  }
  t->field_count = count(c, t->field_count);
  FieldInfo *fields = NULL;
  if (c->read) {
    fields = db_alloc(c->s, t->field_count * sizeof *fields);
    if (!fields) {
      bad(c);
      return;
    }
    t->fields = fields;
  }
  for (uint32_t j = 0; j < t->field_count && !c->failed; ++j) {
    FieldInfo tmp = t->fields[j];
    field(c, f, t->fields, c->read ? &fields[j] : &tmp, j, f->param_count + j);
  }
  t->interval_count = count(c, t->interval_count);
  if (t->interval_count > 2) bad(c);
  uint32_t scope = f->param_count + t->field_count;
  t->boundary = tree(c, t->boundary, scope + t->interval_count, !t->interval_count);
  if (c->read && !c->failed) {
    if (!t->interval_count) {
      if (t->boundary) bad(c);
    } else if (!t->boundary || t->boundary->kind != CORE_OP || t->boundary->op != OP_SYSTEM) {
      bad(c);
    } else {
      for (uint32_t k = 0; k + 1u < t->boundary->argc; k += 2u)
        if (!t->boundary->args[k + 1u] || t->boundary->args[k + 1u]->kind != CORE_PLAM)
          bad(c);
    }
  }
  t->result = terms(c, t->result, f->index_count, scope, 0);
}

static int save_bytes(Store *s, TreeBuf *buf, Blob *blob) {
  Byte *copy = buf->failed ? NULL : db_alloc(s, buf->len);
  if (copy && buf->len) memcpy(copy, buf->bytes, buf->len);
  blob->data = copy;
  blob->len = copy ? buf->len : 0;
  tree_buf_free(buf);
  return copy != NULL || db_error(s, "DB_LIMIT", "canonical byte limit");
}

static int header(Codec *c) {
  Node *n = c->node;
  if (byte(c, DB_FORMAT) != DB_FORMAT) bad(c);
  n->kind = byte(c, n->kind);
  n->size.def = count(c, n->size.def);
  n->size.family = count(c, n->size.family);
  n->size.ctor = count(c, n->size.ctor);
  if (n->kind < 1 || n->kind > 3 ||
      (n->kind == 1 && (n->size.def != 1 || n->size.family || n->size.ctor)) ||
      (n->kind == 2 && (!n->size.family || n->size.def)) ||
      (n->kind == 3 && (!n->size.family || !n->size.def))) bad(c);
  return !c->failed;
}

/* A conversion can disappear from elaborated Core, for example when
   a Fin argument is accepted by unfolding its bound. Preserve the
   normalized inputs in occurrence order. The other roles identify
   premises that can be replayed directly from the checked terms.
   Quoting evidence must never add new links to the declaration. */
int conversion_bytes(Store *s, Node *n, Link *links, Blob *bytes, Blob *slots) {
  Codec c = {0};
  c.s = s;
  c.node = n;
  c.guard = 1;
  byte(&c, DB_FORMAT);
  for (Link *l = links; l && !c.failed; l = l->next) {
    byte(&c, l->role);
    if (l->role & USE_CONVERSION) {
      const Value *v = def_value(&s->m, l->def);
      const Core *term = v ? quote_value(&s->m, 0, v) : NULL;
      tree(&c, term, 0, 0);
    }
  }
  int ok = !s->diag.set && !c.failed && save_bytes(s, &c.out, bytes) &&
           save_bytes(s, &c.slots, slots);
  tree_buf_free(&c.out);
  tree_buf_free(&c.slots);
  return ok;
}

int node_sizes(Store *s, Node *n) {
  Codec c = {0};
  c.s = s;
  c.node = n;
  c.read = 1;
  c.in = n->old_core;
  return header(&c);
}

/* Some syntax disappears at elaboration (for example a type alias or
   cell constructor in Path). Retain both def and family premises. */
static void premises(Codec *c) {
  Store *s = c->s;
  Machine *m = &s->m;
  if (c->read) {
    c->in_premises = 1;
    uint32_t size = count(c, 0);
    if (size > c->node->start.def + c->node->start.family) {
      bad(c);
      c->in_premises = 0;
      return;
    }
    int seen_fam = 0;
    for (uint32_t j = 0; j < size && !c->failed; ++j) {
      unsigned kind = byte(c, 0);
      if (kind > 1u || (kind == 0u && seen_fam)) {
        bad(c);
        break;
      }
      if (kind == 0u) {
        uint32_t d = reference(c, REF_DEF, 0);
        if (c->failed || d >= c->node->start.def || !s->def[d] || (s->uses[d] & SEEN)) {
          bad(c);
          break;
        }
        s->uses[d] |= SEEN;
        s->order[m->read_count++] = d;
      } else {
        seen_fam = 1;
        uint32_t f = reference(c, REF_FAMILY, 0);
        if (c->failed || f >= c->node->start.family || !s->family[f] || (s->family_uses[f] & SEEN)) {
          bad(c);
          break;
        }
        s->family_uses[f] |= SEEN;
        s->family_order[m->family_read_count++] = f;
      }
    }
    c->in_premises = 0;
    return;
  }
  uint32_t nd = 0, nf = 0;
  for (uint32_t j = 0; j < m->read_count; ++j) {
    uint32_t d = s->order[j];
    if (d < c->node->start.def && s->def[d] && !(s->uses[d] & ENCODED))
      s->order[nd++] = d;
  }
  for (uint32_t j = 0; j < m->family_read_count; ++j) {
    uint32_t f = s->family_order[j];
    if (f < c->node->start.family && s->family[f] && !(s->family_uses[f] & ENCODED))
      s->family_order[nf++] = f;
  }
  count(c, nd + nf);
  for (uint32_t j = 0; j < nd; ++j) {
    byte(c, 0);
    reference(c, REF_DEF, s->order[j]);
  }
  for (uint32_t j = 0; j < nf; ++j) {
    byte(c, 1);
    reference(c, REF_FAMILY, s->family_order[j]);
  }
}

static int contents(Codec *c) {
  Node *n = c->node;
  Machine *m = &c->s->m;
  Counts a = n->start;
  if (!header(c)) return 0;
  for (uint32_t j = 0; j < n->size.family && !c->failed; ++j)
    family(c, &m->families[a.family + j], a.family + j);
  if (c->read && !c->failed) {
    uint32_t next_ctor = a.ctor;
    for (uint32_t j = 0; j < n->size.family && !c->failed; ++j) {
      FamilyInfo *f = &m->families[a.family + j];
      if (f->first_ctor != next_ctor) bad(c);
      next_ctor += f->ctor_count;
      for (uint32_t k = f->block_first; k < f->block_first + f->block_count && !c->failed; ++k) {
        if (m->families[k].block_first != f->block_first ||
            m->families[k].block_count != f->block_count) bad(c);
      }
    }
    if (next_ctor != a.ctor + n->size.ctor) bad(c);
  }
  for (uint32_t j = 0; j < n->size.ctor && !c->failed; ++j)
    constructor(c, &m->ctors[a.ctor + j], a.ctor + j);
  for (uint32_t j = 0; j < n->size.def && !c->failed; ++j) {
    DefInfo *d = &m->defs[a.def + j];
    c->def_limit = n->kind == 3 ? j : 0u;
    d->name = symbol(c, d->name);
    d->origin = ORIGIN_PROGRAM;
    d->reflexivity = flag(c, d->reflexivity);
    if (!c->read && !d->annotation) bad(c);
    d->annotation = tree(c, d->annotation, 0, 0);
    d->body = tree(c, d->body, 0, 0);
  }
  c->def_limit = 0u;
  if (!c->failed) premises(c);
  if (c->failed) return 0;
  if (c->read) {
    if (c->in.len || c->names.len) bad(c);
    c->in = n->old_type;
    n->prior_types = db_alloc(c->s, sizeof *n->prior_types * n->size.def);
    if (!n->prior_types) return 0;
  } else if (!save_bytes(c->s, &c->out, &n->core) ||
             !save_bytes(c->s, &c->labels, &n->labels)) return 0;
  c->in_type = 1;
  if (byte(c, DB_FORMAT) != DB_FORMAT || count(c, n->size.def) != n->size.def) bad(c);
  for (uint32_t j = 0; j < n->size.def && !c->failed; ++j) {
    DefInfo *d = &m->defs[a.def + j];
    const Core *type = c->read ? NULL : quote_value(m, 0, d->type);
    const Core *q = tree(c, type, 0, 0);
    if (c->read) n->prior_types[j] = q;
  }
  if (c->read && (c->in.len || c->link)) bad(c);
  return !c->failed && (c->read || save_bytes(c->s, &c->out, &n->type));
}

int encode_node(Store *s, Node *n) {
  Codec c = {0};
  c.s = s;
  c.node = n;
  int ok = contents(&c);
  tree_buf_free(&c.out);
  tree_buf_free(&c.labels);
  if (!ok || s->diag.set) return 0;
  if (!hash_def(n->core, n->type, &n->key))
    return db_error(s, "DB_ENCODING", "SHA-384 digest failed");
  n->changed = !n->saved || !same_key(&n->old_key, &n->key);
  return 1;
}

int decode_node(Store *s, Node *n) {
  Codec c = {0};
  c.s = s;
  c.node = n;
  c.read = 1;
  c.in = n->old_core;
  c.names = n->labels;
  c.link = n->old_links;
  if (!contents(&c)) return 0;
  Machine *m = &s->m;
  m->family_count += n->size.family;
  m->ctor_count += n->size.ctor;
  if (!valid_node_ops(m, n))
    return db_error(s, "DB_CORRUPT", "invalid operation arity or projection");
  for (uint32_t j = 0; j < n->size.family; ++j) {
    FamilyInfo *f = &m->families[n->start.family + j];
    if (f->is_cocell_pos) f->cocell_name = n->name;
  }
  if (n->replay && !replay_precheck(s, n, c.dialog)) return 0;
  for (uint32_t j = 0; j < n->size.def; ++j) {
    DefInfo *d = &m->defs[m->def_count];
    s->subject = m->def = d->name;
    m->fuel = EVAL_FUEL_STEPS;
    m->in_def++;
    d->type = eval_core(m, NULL, d->annotation);
    m->in_def--;
    if (!d->type || m->diag->set)
      return db_error(s, "DB_CORRUPT", "invalid checked type");
    def_compute_task_params(m, d);
    ++m->def_count;
  }
  s->subject = m->def = n->name;
  m->fuel = EVAL_FUEL_STEPS;
  return 1;
}

/* Resource evidence uses the same bounded integers, in entry order. */
int encode_budget(Store *s, Node *n, const IrBudget *budget, uint32_t size) {
  TreeBuf b = {0};
  tree_byte(&b, DB_FORMAT);
  tree_leb(&b, size);
  for (uint32_t i = 0; i < size; ++i) {
    tree_leb(&b, budget[i].words);
    tree_leb(&b, budget[i].stack);
    tree_leb(&b, budget[i].steps);
    tree_leb(&b, budget[i].inputs);
  }
  return save_bytes(s, &b, &n->budget);
}

/* Scalar evidence still begins with the format byte. A Task record has
   its own tag and version. The underlying declaration key is unchanged. */
int encode_task_budget(Store *s, Node *n, const TaskBudget *budget) {
  TreeBuf b = {0};
  tree_byte(&b, 0x54);
  tree_byte(&b, 1);
  tree_leb(&b, budget->prompts);
  tree_leb(&b, budget->wall_ms);
  tree_leb(&b, budget->events);
  tree_leb(&b, budget->event_bytes);
  tree_leb(&b, budget->reply_bytes);
  tree_leb(&b, budget->inputs);
  tree_leb(&b, budget->input_bytes);
  tree_byte(&b, budget->writes != 0);
  return save_bytes(s, &b, &n->budget);
}

static int read_leb_u32(Blob *b, uint32_t max, uint32_t *out) {
  uint64_t v = 0;
  for (unsigned k = 0; k < 35; k += 7) {
    if (!b->len) return 0;
    Byte p = *b->data++;
    --b->len;
    v |= (uint64_t)(p & 127u) << k;
    if (p < 128) {
      if (v > max || (k && !p)) return 0;
      *out = (uint32_t)v;
      return 1;
    }
  }
  return 0;
}

int valid_budget_blob(Blob b) {
  if (b.len >= 2 && b.data[0] == 0x54) {
    if (b.data[1] != 1) return 0;
    b.data += 2;
    b.len -= 2;
    uint32_t prompts, wall_ms, events, event_bytes, reply_bytes, inputs, input_bytes;
    if (!read_leb_u32(&b, TASK_PROMPTS_MAX, &prompts) ||
        !read_leb_u32(&b, UINT32_MAX, &wall_ms) || !wall_ms ||
        !read_leb_u32(&b, TASK_PROMPTS_MAX * 4096u, &events) ||
        !read_leb_u32(&b, TASK_STORAGE_MAX, &event_bytes) ||
        !read_leb_u32(&b, TASK_STORAGE_MAX - event_bytes, &reply_bytes) ||
        !read_leb_u32(&b, INPUT_COUNT_MAX, &inputs) ||
        !read_leb_u32(&b, TEXT_BYTES_MAX, &input_bytes))
      return 0;
    return b.len == 1 && b.data[0] <= 1;
  }
  if (b.len >= 1 && b.data[0] == DB_FORMAT) {
    b.data += 1;
    b.len -= 1;
    uint32_t size;
    if (!read_leb_u32(&b, DB_LIMIT, &size) || !size) return 0;
    for (uint32_t i = 0; i < size; ++i) {
      uint32_t words, stack, steps, inputs;
      if (!read_leb_u32(&b, IR_WORDS, &words) ||
          !read_leb_u32(&b, IR_MAX_STACK, &stack) ||
          !read_leb_u32(&b, IR_MAX_STEPS, &steps) ||
          !read_leb_u32(&b, IR_MAX_INPUTS, &inputs) || !inputs)
        return 0;
    }
    return b.len == 0;
  }
  return 0;
}
