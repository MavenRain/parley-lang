/* Group B5 (slice S4): the strict RFC 8259 JSON reader. See json.h. */
#include "json.h"

#include <string.h>

typedef struct JsonReader {
  const char *text;
  size_t len;
  size_t pos;
  char *scratch;
  const JsonSink *sink;
  JsonError *err;
} JsonReader;

/* Records the defect and gives NULL (the failure handle). */
static void *json_fail(JsonReader *r, int kind, size_t offset) {
  r->err->kind = kind;
  r->err->offset = offset;
  return NULL;
}

/* JSON_ERR_TRUNCATED at the end of the input, else JSON_ERR_UNEXPECTED at
   the current position. */
static void *json_fail_here(JsonReader *r) {
  if (r->pos >= r->len)
    return json_fail(r, JSON_ERR_TRUNCATED, r->len);
  return json_fail(r, JSON_ERR_UNEXPECTED, r->pos);
}

static void json_skip_ws(JsonReader *r) {
  while (r->pos < r->len) {
    char c = r->text[r->pos];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r')
      return;
    r->pos++;
  }
}

static int json_is_digit(char c) {
  return c >= '0' && c <= '9';
}

/* The count of digits at TEXT[AT, LEN). */
static size_t json_digit_run(const char *text, size_t len, size_t at) {
  size_t n = 0;
  while (at + n < len && json_is_digit(text[at + n]))
    n++;
  return n;
}

size_t json_number_scan(const char *text, size_t len, int *is_int) {
  size_t p = 0;
  size_t run;
  *is_int = 1;
  if (p < len && text[p] == '-')
    p++;
  run = json_digit_run(text, len, p);
  if (run == 0)
    return 0;
  /* A first `0` is the whole integer part. */
  if (text[p] == '0' && run > 1)
    return 0;
  p += run;
  if (p < len && text[p] == '.') {
    run = json_digit_run(text, len, p + 1);
    if (run == 0)
      return 0;
    p += 1 + run;
    *is_int = 0;
  }
  if (p < len && (text[p] == 'e' || text[p] == 'E')) {
    size_t q = p + 1;
    if (q < len && (text[q] == '+' || text[q] == '-'))
      q++;
    run = json_digit_run(text, len, q);
    if (run == 0)
      return 0;
    p = q + run;
    *is_int = 0;
  }
  return p;
}

/* The value of the hex digit C, or -1. */
static int json_hex_val(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

/* The UTF-16 code unit of the 4 hex digits at TEXT[AT, AT + 4), or -1 when
   one of them is not a hex digit or the input ends. */
static long json_hex4(const JsonReader *r, size_t at) {
  long v = 0;
  size_t i;
  if (at + 4 > r->len)
    return -1;
  for (i = 0; i < 4; i++) {
    int d = json_hex_val(r->text[at + i]);
    if (d < 0)
      return -1;
    v = v * 16 + d;
  }
  return v;
}

/* Writes the UTF-8 form of the code point CP at OUT; gives its length. */
static size_t json_put_utf8(char *out, unsigned long cp) {
  if (cp < 0x80) {
    out[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (char)(0xc0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3f));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (char)(0xe0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
    out[2] = (char)(0x80 | (cp & 0x3f));
    return 3;
  }
  out[0] = (char)(0xf0 | (cp >> 18));
  out[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
  out[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
  out[3] = (char)(0x80 | (cp & 0x3f));
  return 4;
}

/* After json_hex4 fails at FROM: a digit that is not hex and comes before
   the end of the input is the first defect (CODE at WHERE), else the end. */
static void json_hex_fail(JsonReader *r, size_t from, int code, size_t where) {
  size_t i = from;
  while (i < r->len && i < from + 4 && json_hex_val(r->text[i]) >= 0) ++i;
  if (i < r->len && i < from + 4) json_fail(r, code, where);
  else json_fail(r, JSON_ERR_TRUNCATED, r->len);
}

/* One escape; R->pos is at the `\`. Writes the character at OUT and moves
   R->pos after the escape. Gives the count of bytes written, or 0 with the
   defect recorded (each escape writes 1 byte or more). */
static size_t json_escape(JsonReader *r, char *out) {
  size_t at = r->pos;
  long unit;
  long low;
  char c;
  if (at + 1 >= r->len) {
    json_fail(r, JSON_ERR_TRUNCATED, r->len);
    return 0;
  }
  c = r->text[at + 1];
  r->pos = at + 2;
  switch (c) {
  case '"': out[0] = '"'; return 1;
  case '\\': out[0] = '\\'; return 1;
  case '/': out[0] = '/'; return 1;
  case 'b': out[0] = '\b'; return 1;
  case 'f': out[0] = '\f'; return 1;
  case 'n': out[0] = '\n'; return 1;
  case 'r': out[0] = '\r'; return 1;
  case 't': out[0] = '\t'; return 1;
  case 'u': break;
  default:
    json_fail(r, JSON_ERR_BAD_ESCAPE, at);
    return 0;
  }
  unit = json_hex4(r, at + 2);
  if (unit < 0) {
    /* A digit that is not hex comes first, else the input ends in the 4 digits. */
    json_hex_fail(r, at + 2, JSON_ERR_BAD_ESCAPE, at);
    return 0;
  }
  r->pos = at + 6;
  if (unit < 0xd800 || unit > 0xdfff)
    return json_put_utf8(out, (unsigned long)unit);
  /* A high surrogate needs `\u` and a low surrogate immediately after it.
     The end of the input inside that pair is TRUNCATED. */
  if (unit <= 0xdbff && (at + 6 >= r->len || (r->text[at + 6] == '\\' && at + 7 >= r->len))) {
    json_fail(r, JSON_ERR_TRUNCATED, r->len);
    return 0;
  }
  if (unit > 0xdbff || r->text[at + 6] != '\\' || r->text[at + 7] != 'u') {
    json_fail(r, JSON_ERR_BAD_SURROGATE, at);
    return 0;
  }
  low = json_hex4(r, at + 8);
  if (low < 0) {
    json_hex_fail(r, at + 8, JSON_ERR_BAD_SURROGATE, at);
    return 0;
  }
  if (low < 0xdc00 || low > 0xdfff) {
    json_fail(r, JSON_ERR_BAD_SURROGATE, at);
    return 0;
  }
  r->pos = at + 12;
  return json_put_utf8(out, 0x10000ul + (((unsigned long)unit - 0xd800ul) << 10) + ((unsigned long)low - 0xdc00ul));
}

/* A string; R->pos is at the opening quote. Puts the text in R->scratch and
   its length in *OUT_LEN. Gives 1, or 0 with the defect recorded. */
static int json_string(JsonReader *r, size_t *out_len) {
  size_t n = 0;
  r->pos++;
  for (;;) {
    unsigned char c;
    if (r->pos >= r->len) {
      json_fail(r, JSON_ERR_TRUNCATED, r->len);
      return 0;
    }
    c = (unsigned char)r->text[r->pos];
    if (c == '"') {
      r->pos++;
      *out_len = n;
      return 1;
    }
    if (c < 0x20) {
      json_fail(r, JSON_ERR_CONTROL_CHAR, r->pos);
      return 0;
    }
    if (c == '\\') {
      size_t wrote = json_escape(r, r->scratch + n);
      if (wrote == 0)
        return 0;
      n += wrote;
      continue;
    }
    r->scratch[n++] = (char)c;
    r->pos++;
  }
}

/* The rest of the word WORD (its first character is at R->pos). 1, or 0
   with the defect recorded. */
static int json_word(JsonReader *r, const char *word) {
  size_t n = strlen(word);
  size_t i;
  for (i = 1; i < n; i++) {
    if (r->pos + i >= r->len) {
      json_fail(r, JSON_ERR_TRUNCATED, r->len);
      return 0;
    }
    if (r->text[r->pos + i] != word[i]) {
      json_fail(r, JSON_ERR_UNEXPECTED, r->pos + i);
      return 0;
    }
  }
  r->pos += n;
  return 1;
}

static void *json_value(JsonReader *r, int depth);

/* An array; R->pos is after the `[`. */
static void *json_array(JsonReader *r, int depth) {
  const JsonSink *s = r->sink;
  void *array = s->array_new(s->ctx);
  json_skip_ws(r);
  if (r->pos < r->len && r->text[r->pos] == ']') {
    r->pos++;
    return s->array_end(s->ctx, array);
  }
  for (;;) {
    void *item = json_value(r, depth);
    if (item == NULL)
      return NULL;
    array = s->array_push(s->ctx, array, item);
    json_skip_ws(r);
    if (r->pos < r->len && r->text[r->pos] == ']') {
      r->pos++;
      return s->array_end(s->ctx, array);
    }
    if (r->pos >= r->len || r->text[r->pos] != ',')
      return json_fail_here(r);
    r->pos++;
    json_skip_ws(r);
  }
}

/* An object; R->pos is after the `{`. */
static void *json_object(JsonReader *r, int depth) {
  const JsonSink *s = r->sink;
  void *object = s->object_new(s->ctx);
  json_skip_ws(r);
  if (r->pos < r->len && r->text[r->pos] == '}') {
    r->pos++;
    return s->object_end(s->ctx, object);
  }
  for (;;) {
    size_t key_at = r->pos;
    size_t key_len = 0;
    int dup = 0;
    void *key;
    void *item;
    if (r->pos >= r->len || r->text[r->pos] != '"')
      return json_fail_here(r);
    if (!json_string(r, &key_len))
      return NULL;
    key = s->object_key(s->ctx, object, r->scratch, key_len, &dup);
    if (dup)
      return json_fail(r, JSON_ERR_DUPLICATE_KEY, key_at);
    json_skip_ws(r);
    if (r->pos >= r->len || r->text[r->pos] != ':')
      return json_fail_here(r);
    r->pos++;
    json_skip_ws(r);
    item = json_value(r, depth);
    if (item == NULL)
      return NULL;
    object = s->object_put(s->ctx, object, key, item);
    json_skip_ws(r);
    if (r->pos < r->len && r->text[r->pos] == '}') {
      r->pos++;
      return s->object_end(s->ctx, object);
    }
    if (r->pos >= r->len || r->text[r->pos] != ',')
      return json_fail_here(r);
    r->pos++;
    json_skip_ws(r);
  }
}

/* One value at R->pos (no white space before it). DEPTH is the count of
   arrays and objects that are open around it. */
static void *json_value(JsonReader *r, int depth) {
  const JsonSink *s = r->sink;
  size_t at = r->pos;
  size_t n = 0;
  int is_int = 1;
  char c;
  if (at >= r->len)
    return json_fail(r, JSON_ERR_TRUNCATED, r->len);
  c = r->text[at];
  switch (c) {
  case '"':
    if (!json_string(r, &n))
      return NULL;
    return s->text_value(s->ctx, r->scratch, n);
  case '[':
  case '{':
    if (depth >= JSON_MAX_DEPTH)
      return json_fail(r, JSON_ERR_TOO_DEEP, at);
    r->pos++;
    return c == '[' ? json_array(r, depth + 1) : json_object(r, depth + 1);
  case 't':
    return json_word(r, "true") ? s->bool_value(s->ctx, 1) : NULL;
  case 'f':
    return json_word(r, "false") ? s->bool_value(s->ctx, 0) : NULL;
  case 'n':
    return json_word(r, "null") ? s->null_value(s->ctx) : NULL;
  default:
    break;
  }
  if (c != '-' && !json_is_digit(c))
    return json_fail(r, JSON_ERR_UNEXPECTED, at);
  n = json_number_scan(r->text + at, r->len - at, &is_int);
  if (n == 0)
    return json_fail(r, JSON_ERR_BAD_NUMBER, at);
  r->pos = at + n;
  if (is_int)
    return s->int_value(s->ctx, r->text + at, n);
  return s->decimal_value(s->ctx, r->text + at, n);
}

void *json_parse(const char *text, size_t len, char *scratch, const JsonSink *sink, JsonError *err) {
  JsonReader r;
  void *value;
  r.text = text;
  r.len = len;
  r.pos = 0;
  r.scratch = scratch;
  r.sink = sink;
  r.err = err;
  json_skip_ws(&r);
  value = json_value(&r, 0);
  if (value == NULL)
    return NULL;
  json_skip_ws(&r);
  if (r.pos < r.len)
    return json_fail(&r, JSON_ERR_TRAILING, r.pos);
  return value;
}

/* The count of bytes of the canonical form of the byte C in a string. */
static size_t json_quoted_width(unsigned char c) {
  switch (c) {
  case '"': case '\\': case '\b': case '\f': case '\n': case '\r': case '\t':
    return 2;
  default:
    return c < 0x20 ? 6 : 1;
  }
}

size_t json_quoted_len(const char *utf8, size_t len) {
  size_t n = 2;
  size_t i;
  for (i = 0; i < len; i++)
    n += json_quoted_width((unsigned char)utf8[i]);
  return n;
}

/* The letter of the 2-byte escape of C, or 0 when C has none. */
static char json_short_escape(unsigned char c) {
  switch (c) {
  case '"': return '"';
  case '\\': return '\\';
  case '\b': return 'b';
  case '\f': return 'f';
  case '\n': return 'n';
  case '\r': return 'r';
  case '\t': return 't';
  default: return 0;
  }
}

void json_quote(const char *utf8, size_t len, char *out) {
  static const char digits[] = "0123456789abcdef";
  size_t n = 0;
  size_t i;
  out[n++] = '"';
  for (i = 0; i < len; i++) {
    unsigned char c = (unsigned char)utf8[i];
    char letter = json_short_escape(c);
    if (letter != 0) {
      out[n++] = '\\';
      out[n++] = letter;
      continue;
    }
    if (c >= 0x20) {
      out[n++] = (char)c;
      continue;
    }
    out[n++] = '\\';
    out[n++] = 'u';
    out[n++] = '0';
    out[n++] = '0';
    out[n++] = digits[c >> 4];
    out[n++] = digits[c & 15];
  }
  out[n] = '"';
}
