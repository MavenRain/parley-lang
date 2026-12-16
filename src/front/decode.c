/* Finite cell codec. Constructor ordinals and field order, like Core,
   are independent of display names. Validate the entire input before
   constructing values. No user callbacks or provider schemas. */
#include "front/data.h"

#include <string.h>

#define CODEC_DEPTH 16u
#define CODEC_FIELDS 32u
#define CODEC_WORK 256u
#define JSON_DEPTH 32u
#define JSON_NODES 512u

/* Bound the expanded signature across all arms, including unused ones.
   A field may mention only a previous, closed, nonrecursive point cell
   or one of the four primitive field types below. */
static int signature(Machine *m, uint32_t id, unsigned depth, unsigned *work) {
  if (id >= m->family_count || depth > CODEC_DEPTH || !*work) return 0;
  const FamilyInfo *f = &m->families[id];
  if (f->param_count || f->index_count || f->block_count != 1 || f->universe ||
      f->is_cocell_pos || !f->ctor_count || f->first_ctor >= m->ctor_count ||
      f->ctor_count > m->ctor_count - f->first_ctor) return 0;
  /* Do not introduce values that would bypass the static premises of
     a restricted constructor. */
  if (f->origin == ORIGIN_DOMAIN && (!strcmp(f->name, "Limits") || !strcmp(f->name, "InputLimits") ||
                                    !strcmp(f->name, "Agent")))
    return 0;
  if (f->ctor_count > *work) return 0;
  *work -= f->ctor_count;
  for (uint32_t i = 0; i < f->ctor_count; ++i) {
    const CtorInfo *ct = &m->ctors[f->first_ctor + i];
    if (!ct->name || ct->family != id || ct->interval_count || ct->field_count > CODEC_FIELDS ||
        ct->field_count > *work) return 0;
    *work -= ct->field_count;
    for (uint32_t j = 0; j < ct->field_count; ++j) {
      const FieldInfo *field = &ct->fields[j];
      const Core *t = field->type;
      if (field->dependent || field->recursive || field->fun || field->path ||
          !t || t->kind != CORE_OP || t->argc) return 0;
      if (t->op == OP_FAMILY) {
        if (t->inst >= id || !signature(m, t->inst, depth + 1, work)) return 0;
      } else if (t->op != OP_NAT && t->op != OP_FLAG && t->op != OP_TEXT && t->op != OP_UNIT) {
        return 0;
      }
    }
  }
  return 1;
}

int codec_accepts(Machine *m, const Value *target) {
  unsigned work = CODEC_WORK;
  return val_is(target, OP_FAMILY) && !target->argc && signature(m, target->inst, 1, &work);
}

/* These four ordinals are those of DecodeFault in the embedded domain. */
typedef enum { INVALID_TEXT, INVALID_SYNTAX, WRONG_SHAPE, TOO_LARGE, VALID } Verdict;

typedef struct {
  uint16_t start, len, children;
  char kind;
} Json;

typedef struct {
  TextSpan text;
  size_t pos;
  unsigned count;
  int bad_text;
  Json nodes[JSON_NODES];
} Reader;

static char peek(const Reader *r) {
  return r->pos < r->text.len ? r->text.data[r->pos] : 0;
}

static int eat(Reader *r, char c) {
  if (peek(r) != c) return 0;
  ++r->pos;
  return 1;
}

static void space(Reader *r) {
  while (eat(r, ' ') || eat(r, '\t') || eat(r, '\n') || eat(r, '\r')) {}
}

static int digits(Reader *r) {
  size_t start = r->pos;
  while (peek(r) >= '0' && peek(r) <= '9') ++r->pos;
  return r->pos != start;
}

/* Accept JSON number syntax here. Only unsigned decimal integers are
   eligible for a Nat or an ordinal during the typed pass. */
static int number(Reader *r) {
  eat(r, '-');
  if (!eat(r, '0') && !digits(r)) return 0;
  if (eat(r, '.') && !digits(r)) return 0;
  if (eat(r, 'E') || eat(r, 'e')) {
    if (!eat(r, '+')) eat(r, '-');
    if (!digits(r)) return 0;
  }
  return 1;
}

static Verdict string(Reader *r) {
  size_t used = 0;
  TextSpan span;
  StringStatus status = text_string(NULL, r->text.data + r->pos, r->text.len - r->pos, &used, &span);
  if (status == STRING_UTF8) {
    r->pos += used;
    r->bad_text = 1;
    return VALID;
  }
  if (status != STRING_OK) return INVALID_SYNTAX;
  r->pos += used;
  return VALID;
}

/* Preorder spans over the original bytes. A valid but unsupported object
   still needs a full syntax check before it can be called a shape error. */
static Verdict parse(Reader *r, unsigned depth) {
  space(r);
  char c = peek(r);
  if (c != '[' && c != '{' && c != '"' && c != 'n' && c != 't' && c != 'f' &&
      c != '-' && (c < '0' || c > '9'))
    return INVALID_SYNTAX;
  if (depth > JSON_DEPTH || r->count >= JSON_NODES) return TOO_LARGE;
  size_t start = r->pos;
  Json *node = &r->nodes[r->count++];
  node->start = (uint16_t)start;
  node->children = 0;
  node->kind = c;
  if (c == '[' || c == '{') {
    ++r->pos;
    char end = c == '[' ? ']' : '}';
    space(r);
    if (!eat(r, end)) {
      do {
        if (c == '{') {
          space(r);
          Verdict key = string(r);
          if (key != VALID) return key;
          space(r);
          if (!eat(r, ':')) return INVALID_SYNTAX;
        }
        Verdict child = parse(r, depth + 1);
        if (child != VALID) return child;
        ++node->children;
        space(r);
      } while (eat(r, ','));
      if (!eat(r, end)) return INVALID_SYNTAX;
    }
  } else if (c == '"') {
    Verdict v = string(r);
    if (v != VALID) return v;
  } else if (c == 'n' || c == 't' || c == 'f') {
    const char *word = c == 'n' ? "null" : c == 't' ? "true" : "false";
    while (*word) if (!eat(r, *word++)) return INVALID_SYNTAX;
  } else {
    if (!number(r)) return INVALID_SYNTAX;
    node->kind = '#';
  }
  node->len = (uint16_t)(r->pos - start);
  return VALID;
}

static int natural(const Reader *r, const Json *node, uint64_t *out) {
  if (node->kind != '#') return 0;
  uint64_t n = 0;
  for (size_t i = 0; i < node->len; ++i) {
    unsigned d = (unsigned char)r->text.data[node->start + i] - (unsigned)'0';
    if (d > 9 || n > (UINT64_MAX - d) / 10u) return 0;
    n = n * 10u + d;
  }
  *out = n;
  return 1;
}

/* Signature validation bounds recursion and the number of fields.
   A shape mismatch returns NULL without setting a compiler diagnostic. */
static const Value *read_value(Machine *m, const Reader *r, unsigned *index, Op op, uint32_t id) {
  if (*index >= r->count) return NULL;
  const Json *v = &r->nodes[(*index)++];
  uint64_t n;
  if (op == OP_NAT)
    return natural(r, v, &n) ? val_nat(m, n) : NULL;
  if (op == OP_UNIT)
    return v->kind == 'n' ? val_make(m, OP_UNIT_VAL, 0, 0, NULL, NULL, NULL) : NULL;
  if (op == OP_FLAG) {
    if (v->kind != 't' && v->kind != 'f') return NULL;
    return val_make(m, v->kind == 't' ? OP_FLAG_YES : OP_FLAG_NO, 0, 0, NULL, NULL, NULL);
  }
  if (op == OP_TEXT) {
    if (v->kind != '"') return NULL;
    TextSpan text;
    size_t used = 0;
    StringStatus status = text_string(m->arena, r->text.data + v->start, v->len, &used, &text);
    if (status == STRING_OOM) diag_fail(m->diag, "OOM", m->def, "no memory for decoded text");
    return status == STRING_OK && used == v->len ? val_text(m, text) : NULL;
  }
  if (op != OP_FAMILY || v->kind != '[' || !v->children || *index >= r->count ||
      !natural(r, &r->nodes[(*index)++], &n)) return NULL;
  const FamilyInfo *f = &m->families[id];
  if (n >= f->ctor_count) return NULL;
  uint32_t tag = f->first_ctor + (uint32_t)n;
  const CtorInfo *ct = &m->ctors[tag];
  if (v->children != ct->field_count + 1) return NULL;
  const Value *args[CODEC_FIELDS];
  for (uint32_t i = 0; i < ct->field_count; ++i) {
    const Core *type = ct->fields[i].type;
    args[i] = read_value(m, r, index, type->op, type->inst);
    if (!args[i]) return NULL;
  }
  return val_ctor(m, tag, args, ct->field_count);
}

const Value *decode_cell(Machine *m, const Value *target, TextSpan input) {
  if (!codec_accepts(m, target)) {
    diag_fail(m->diag, "REFUSE_CODEC", m->def, "invalid decode target");
    return NULL;
  }
  Reader r;
  r.text = input;
  r.count = 0;
  r.pos = 0;
  r.bad_text = 0;
  const Value *value = NULL;
  Verdict verdict;
  if (input.len > DECODE_BYTES_MAX) verdict = TOO_LARGE;
  else if (!text_valid(input.data, input.len)) verdict = INVALID_TEXT;
  else {
    verdict = parse(&r, 1);
    if (verdict == VALID) {
      space(&r);
      if (r.pos != input.len) verdict = INVALID_SYNTAX;
      else if (r.bad_text) verdict = INVALID_TEXT;
      else {
        unsigned index = 0;
        value = read_value(m, &r, &index, OP_FAMILY, target->inst);
        if (m->diag->set) return NULL;
        if (!value || index != r.count) verdict = WRONG_SHAPE;
      }
    }
  }
  if (verdict != VALID) value = data_point(m, "DecodeFault", (uint32_t)verdict, NULL, 0);
  const Value *args[3] = {target, data_type(m, "DecodeFault"), value};
  return data_point(m, "Result", verdict == VALID ? 0u : 1u, args, 3);
}
