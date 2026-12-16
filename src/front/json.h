/* Group B5 (slice S4): a strict RFC 8259 JSON reader and the string form of
   the canonical printer. Pure C99 on byte buffers. The reader does not know
   the value type of the evaluator: it gives each value to a JsonSink.
   Q-S4-7 (a): an integer is a digit string for `Int`; a number with a
   fraction or an exponent keeps its text; depth above JSON_MAX_DEPTH and a
   duplicate key are errors. */
#ifndef LANG_FRONT_JSON_H
#define LANG_FRONT_JSON_H

#include <stddef.h>

#define JSON_MAX_DEPTH 512

/* The error classes. The numbers are the codes that `jsonError` gives to
   the domain def `jsonParse`; do not change the order. */
enum {
  JSON_ERR_UNEXPECTED = 0,  /* a character that no rule accepts here */
  JSON_ERR_TRUNCATED,       /* the input ends in a value (or has no value) */
  JSON_ERR_TRAILING,        /* a character after the top value */
  JSON_ERR_BAD_ESCAPE,      /* a `\` escape that RFC 8259 does not list */
  JSON_ERR_BAD_SURROGATE,   /* a `\u` surrogate with no partner */
  JSON_ERR_CONTROL_CHAR,    /* a raw U+0000 to U+001F in a string */
  JSON_ERR_BAD_NUMBER,      /* a number that is not in the grammar */
  JSON_ERR_DUPLICATE_KEY,   /* a key that the object already has */
  JSON_ERR_TOO_DEEP,        /* nesting above JSON_MAX_DEPTH */
  JSON_ERR_COUNT
};

typedef struct JsonError {
  int kind;       /* a JSON_ERR_* value */
  size_t offset;  /* the byte offset of the defect in the input */
} JsonError;

/* The value builder. Each function is total and gives a handle that is not
   NULL. TEXT arguments are valid UTF-8 and are not kept by the reader: the
   sink copies them. */
typedef struct JsonSink {
  void *ctx;
  void *(*null_value)(void *ctx);
  void *(*bool_value)(void *ctx, int b);
  /* DIGITS is `-`? then decimal digits (`-0` can occur). */
  void *(*int_value)(void *ctx, const char *digits, size_t len);
  /* TEXT is a number with a fraction or an exponent, as written. */
  void *(*decimal_value)(void *ctx, const char *text, size_t len);
  void *(*text_value)(void *ctx, const char *utf8, size_t len);
  void *(*array_new)(void *ctx);
  /* Adds ITEM at the end; gives the array handle to use from now on. */
  void *(*array_push)(void *ctx, void *array, void *item);
  void *(*array_end)(void *ctx, void *array);
  void *(*object_new)(void *ctx);
  /* Gives a key handle for object_put; sets *DUP to 1 when OBJECT already
     has this key (the reader then stops with JSON_ERR_DUPLICATE_KEY). */
  void *(*object_key)(void *ctx, void *object, const char *utf8, size_t len, int *dup);
  void *(*object_put)(void *ctx, void *object, void *key, void *item);
  void *(*object_end)(void *ctx, void *object);
} JsonSink;

/* Reads the one JSON value of TEXT[0, LEN) (valid UTF-8). SCRATCH has room
   for LEN bytes. Gives the handle of the value, or NULL with *ERR set to
   the first defect in reading order. The time is linear in LEN plus the
   time of the sink calls. */
void *json_parse(const char *text, size_t len, char *scratch, const JsonSink *sink, JsonError *err);

/* The length of the JSON number at the start of TEXT[0, LEN): the longest
   match of `-? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?`. 0 when
   there is no number or when the text after a `-`, a `.` or an exponent
   mark is not a digit, or a digit comes after a first `0`. *IS_INT is 1
   when the number has no fraction and no exponent. */
size_t json_number_scan(const char *text, size_t len, int *is_int);

/* The canonical string form of UTF8[0, LEN) with its 2 quotes: `\"`, `\\`,
   `\b \f \n \r \t`, `\u00xx` (lower case) for each other character below
   U+0020, and each other byte as it is. json_quote writes
   json_quoted_len bytes. */
size_t json_quoted_len(const char *utf8, size_t len);
void json_quote(const char *utf8, size_t len, char *out);

#endif
