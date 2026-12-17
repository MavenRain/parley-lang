/* Port of errand-lang src/check_json.c at the revision in PIN.
   The caller supplies counts and budgets from ordinary Parley admission. */
#include "check_json.h"

#include <string.h>

#include "db/db.h"
#include "front/json.h"
#include "front/text.h"

#define JSON_CHUNK_BYTES 256u

static int flush_quoted_chunk(FILE *out, const char *clean, size_t len) {
  char quoted[JSON_CHUNK_BYTES * 6u + 2u];
  if (!len) return 1;
  size_t n = json_quoted_len(clean, len) - 2u;
  json_quote(clean, len, quoted);
  return fwrite(quoted + 1u, 1u, n, out) == n;
}

/* An OS path may contain arbitrary bytes. A bounded diagnostic may also
   stop inside a scalar. Replace each invalid byte with U+FFFD. */
static int put_string(FILE *out, const char *s) {
  char clean[JSON_CHUNK_BYTES];
  size_t used = 0, len = strlen(s);
  if (fputc('"', out) == EOF) return 0;
  for (size_t pos = 0; pos < len;) {
    size_t w = utf8_width(s + pos, len - pos);
    size_t n = w ? w : 3;
    if (used + n > sizeof clean) {
      if (!flush_quoted_chunk(out, clean, used)) return 0;
      used = 0;
    }
    memcpy(clean + used, w ? s + pos : "\xef\xbf\xbd", n);
    used += n;
    pos += w ? w : 1;
  }
  return flush_quoted_chunk(out, clean, used) && fputc('"', out) != EOF;
}

static int write_entries(FILE *out, const CheckReport *report) {
  for (size_t i = 0; i < report->entry_count; ++i) {
    const CheckEntry *e = &report->entries[i];
    if (i && fputc(',', out) == EOF) return 0;
    if (fputs("{\"kind\":\"entry\",\"name\":", out) == EOF ||
        !put_string(out, e->name) ||
        fprintf(out, ",\"prompts\":%u,\"wall_ms\":%u}", e->prompts, e->wall_ms) < 0)
      return 0;
  }
  return 1;
}

static int write_diagnostic(FILE *out, const Diag *diag) {
  const char *def = diag_name(diag);
  if (!strcmp(def, "-")) def = "";
  if (fputs("{\"code\":", out) == EOF || !put_string(out, diag->code) ||
      fputs(",\"def\":", out) == EOF || !put_string(out, def)) return 0;
  if (diag->line > 0 && diag->col > 0) {
    if (fprintf(out, ",\"line\":%d,\"col\":%d", diag->line, diag->col) < 0) return 0;
  } else if (fputs(",\"line\":null,\"col\":null", out) == EOF) return 0;
  return fputs(",\"message\":", out) != EOF && put_string(out, diag->msg) &&
         fputs(",\"hint\":", out) != EOF && put_string(out, db_help(diag->code)->hint) &&
         fputc('}', out) != EOF;
}

int check_json_write(FILE *out, const CheckReport *report, int ok, const Diag *diag) {
  if (fprintf(out,
              "{\"schema\":\"parley-check-v1\",\"ok\":%s,"
              "\"counts\":{\"parsed\":%zu,\"typed\":%u,\"laws_discharged\":%u},"
              "\"entries\":[", ok ? "true" : "false",
              report->parsed, report->typed, report->laws_discharged) < 0) return 0;
  if (ok && !write_entries(out, report)) return 0;
  if (fputs("],\"diagnostics\":[", out) == EOF) return 0;
  if (!ok && !write_diagnostic(out, diag)) return 0;
  return fputs("]}\n", out) != EOF && fflush(out) == 0 && !ferror(out);
}
