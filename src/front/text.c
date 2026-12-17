#include "front/text.h"

#include <string.h>

/* Return the width of one scalar. Reject non-shortest forms, surrogates
   and scalars above U+10FFFF, without reading past the supplied span. */
size_t utf8_width(const char *p, size_t n) {
  const unsigned char *s = (const unsigned char *)p;
  if (!n) return 0;
  unsigned a = s[0];
  if (a < 0x80) return 1;
  if (a < 0xc2 || a > 0xf4) return 0;
  size_t k = a < 0xe0 ? 2u : a < 0xf0 ? 3u : 4u;
  if (n < k) return 0;
  for (size_t i = 1; i < k; ++i)
    if ((s[i] & 0xc0u) != 0x80u) return 0;
  if ((a == 0xe0 && s[1] < 0xa0) || (a == 0xed && s[1] >= 0xa0) ||
      (a == 0xf0 && s[1] < 0x90) || (a == 0xf4 && s[1] >= 0x90)) return 0;
  return k;
}

int utf8_valid(const char *p, size_t n) {
  if (!p && n) return 0;
  for (size_t i = 0; i < n;) {
    size_t k = utf8_width(p + i, n - i);
    if (!k) return 0;
    i += k;
  }
  return 1;
}

int text_valid(const char *p, size_t n) {
  return n <= TEXT_BYTES_MAX && utf8_valid(p, n);
}

int text_order(TextSpan a, TextSpan b) {
  size_t n = a.len < b.len ? a.len : b.len;
  int cmp = n ? memcmp(a.data, b.data, n) : 0;
  if (cmp) return cmp < 0 ? -1 : 1;
  return (a.len > b.len) - (a.len < b.len);
}

static int hex4(const char *s, size_t n, unsigned *v) {
  if (n < 4) return 0;
  unsigned x = 0;
  for (unsigned i = 0; i < 4; ++i) {
    unsigned char c = (unsigned char)s[i];
    x *= 16;
    if (c >= '0' && c <= '9') x += c - '0';
    else if (c >= 'a' && c <= 'f') x += c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') x += c - 'A' + 10;
    else return 0;
  }
  *v = x;
  return 1;
}

static size_t encode(unsigned x, char buf[4]) {
  if (x < 0x80) {
    buf[0] = (char)x;
    return 1;
  }
  size_t n = x < 0x800 ? 2u : x < 0x10000 ? 3u : 4u;
  for (size_t i = n - 1; i; --i) {
    buf[i] = (char)(0x80u | (x & 63u));
    x >>= 6;
  }
  buf[0] = (char)((n == 2 ? 0xc0u : n == 3 ? 0xe0u : 0xf0u) | x);
  return n;
}

/* The first byte after the backslash is at *pos. */
static StringStatus escape(const char *p, size_t n, size_t *pos, char buf[4], size_t *k, int *bad_utf8) {
  if (*pos >= n) return STRING_SYNTAX;
  char c = p[(*pos)++];
  *k = 1;
  switch (c) {
  case '"': case '/': case '\\': buf[0] = c; break;
  case 'b': buf[0] = '\b'; break;
  case 'f': buf[0] = '\f'; break;
  case 'n': buf[0] = '\n'; break;
  case 'r': buf[0] = '\r'; break;
  case 't': buf[0] = '\t'; break;
  case 'u': {
    unsigned x;
    if (!hex4(p + *pos, n - *pos, &x)) return STRING_SYNTAX;
    *pos += 4;
    if (x >= 0xdc00 && x <= 0xdfff) {
      *bad_utf8 = 1;
      *k = 0;
      return STRING_OK;
    }
    if (x >= 0xd800 && x <= 0xdbff) {
      if (n - *pos >= 2 && p[*pos] == '\\' && p[*pos + 1] == 'u') {
        unsigned y;
        *pos += 2;
        if (!hex4(p + *pos, n - *pos, &y)) return STRING_SYNTAX;
        *pos += 4;
        if (y < 0xdc00 || y > 0xdfff) {
          *bad_utf8 = 1;
          *k = 0;
          return STRING_OK;
        }
        x = 0x10000u + ((x - 0xd800u) << 10) + (y - 0xdc00u);
      } else {
        *bad_utf8 = 1;
        *k = 0;
        return STRING_OK;
      }
    }
    *k = encode(x, buf);
    break;
  }
  default: return STRING_SYNTAX;
  }
  return STRING_OK;
}

static StringStatus scan(const char *p, size_t n, char *dst, size_t cap, size_t *used, size_t *len) {
  if (!n || !p || p[0] != '"') return STRING_SYNTAX;
  size_t at = 0;
  int bad_utf8 = 0;
  for (size_t i = 1; i < n;) {
    const char *src = p + i;
    char buf[4];
    size_t k;
    if (p[i] == '"') {
      *used = i + 1;
      *len = at;
      return bad_utf8 ? STRING_UTF8 : STRING_OK;
    }
    if ((unsigned char)p[i] < 0x20) return STRING_SYNTAX;
    if (p[i] == '\\') {
      ++i;
      StringStatus status = escape(p, n, &i, buf, &k, &bad_utf8);
      if (status != STRING_OK) return status;
      src = buf;
    } else {
      k = utf8_width(src, n - i);
      if (!k) {
        bad_utf8 = 1;
        ++i;
        continue;
      }
      i += k;
    }
    if (!bad_utf8) {
      if (k > cap - at) return STRING_SIZE;
      if (dst && k) memcpy(dst + at, src, k);
      at += k;
    }
  }
  return STRING_SYNTAX;
}

StringStatus text_string(Arena *arena, const char *p, size_t n, size_t *used, TextSpan *out) {
  out->data = NULL;
  out->len = 0;
  StringStatus status = scan(p, n, NULL, TEXT_BYTES_MAX, used, &out->len);
  if (status != STRING_OK || !arena) return status;
  if (!out->len) {
    out->data = "";
    return STRING_OK;
  }
  char *dst = arena_alloc(arena, out->len);
  if (!dst) return STRING_OOM;
  status = scan(p, *used, dst, out->len, used, &out->len);
  if (status == STRING_OK) out->data = dst;
  return status;
}
