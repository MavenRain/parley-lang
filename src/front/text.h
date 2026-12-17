#ifndef LANG_FRONT_TEXT_H
#define LANG_FRONT_TEXT_H

#include "front/base.h"

#define TEXT_BYTES_MAX 65536u
#define DECODE_BYTES_MAX 8192u

/* Validated spans are immutable and may contain zero bytes. */
typedef struct {
  const char *data;
  size_t len;
} TextSpan;

typedef enum {
  STRING_OK, STRING_SYNTAX, STRING_UTF8, STRING_SIZE, STRING_OOM
} StringStatus;

/* Byte width of the first UTF-8 scalar, zero on invalid or empty input. */
size_t utf8_width(const char *p, size_t n);
int utf8_valid(const char *p, size_t n);
int text_valid(const char *p, size_t n); /* also checks the single Text quota */
int text_order(TextSpan a, TextSpan b);
/* Consume one JSON string, including both quotes. With a null arena, only
   validate and measure. Allocation follows a successful measurement. */
StringStatus text_string(Arena *arena, const char *p, size_t n, size_t *used, TextSpan *out);

#endif
