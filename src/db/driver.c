/* One command, one snapshot, one writer at a time. */
#include "db/internal.h"

#include <stdio.h>

static size_t utf8_len(const Byte *p) {
  Byte b0 = p[0];
  if (b0 < 0x80u) return 1u;
  if (b0 >= 0xc2u && b0 <= 0xdfu && (p[1] & 0xc0u) == 0x80u) return 2u;
  if (b0 >= 0xe0u && b0 <= 0xefu && (p[1] & 0xc0u) == 0x80u && (p[2] & 0xc0u) == 0x80u) {
    if ((b0 == 0xe0u && p[1] < 0xa0u) || (b0 == 0xedu && p[1] >= 0xa0u)) return 0u;
    return 3u;
  }
  if (b0 >= 0xf0u && b0 <= 0xf4u && (p[1] & 0xc0u) == 0x80u &&
      (p[2] & 0xc0u) == 0x80u && (p[3] & 0xc0u) == 0x80u) {
    if ((b0 == 0xf0u && p[1] < 0x90u) || (b0 == 0xf4u && p[1] >= 0x90u)) return 0u;
    return 4u;
  }
  return 0u;
}

void db_json(FILE *out, const char *str) {
  fputc('"', out);
  for (const Byte *p = (const Byte *)str; *p;) {
    if (*p < 32u || *p == 127u) {
      fprintf(out, "\\u%04x", *p);
      ++p;
    } else if (*p < 127u) {
      if (*p == '"' || *p == '\\') fputc('\\', out);
      fputc(*p, out);
      ++p;
    } else {
      size_t n = utf8_len(p);
      if (n) {
        fwrite(p, 1, n, out);
        p += n;
      } else {
        fputs("\\ufffd", out);
        ++p;
      }
    }
  }
  fputc('"', out);
}

void db_hex(FILE *out, const Key *key) {
  for (unsigned i = 0; i < DB_KEY_BYTES; ++i) fprintf(out, "%02x", key->bytes[i]);
}

static void fault(Store *s) {
  Diag *d = &s->diag;
  if (!d->set) db_error(s, "DB_IO", "storage operation failed");
  fputs("{\"operation\":", stderr);
  db_json(stderr, s->op);
  fputs(",\"code\":", stderr);
  db_json(stderr, d->code);
  fputs(",\"name\":", stderr);
  db_json(stderr, !strcmp(d->def, "-") && s->subject ? s->subject : d->def);
  fputs(",\"constraint\":", stderr);
  db_json(stderr, d->msg);
  fputs(",\"hint\":", stderr);
  db_json(stderr, db_help(d->code)->hint);
  fprintf(stderr, ",\"line\":%d,\"column\":%d}\n", d->line, d->col);
}

static int add(Store *s, const char *file) {
  s->subject = file;
  char *source = NULL;
  size_t len = 0;
  if (!read_source(&s->arena, file, &source, &len, &s->diag)) return 0;
  if (!read_graph(s, file, source, len)) return 0;
  if (!s->submitted) return db_error(s, "DB_NAME", "no declarations to add");
  return write_graph(s);
}

static int run(Store *s, const char *path, const char *arg, const char *second) {
  int adding = !strcmp(s->op, "add");
  int renaming = !strcmp(s->op, "rename");
  int importing = !strcmp(s->op, "import");
  int copying = importing || !strcmp(s->op, "export");
  int ok = db_open(s, importing ? arg : path, adding, adding || renaming);
  if (ok) {
    if (adding) ok = add(s, arg);
    else if (renaming) ok = rename_binding(s, arg, second);
    else if (copying) ok = snapshot(s, importing ? path : arg);
    else ok = db_query(s, s->op, arg);
  }
  if (ok && !copying && !s->diag.set) ok = sql_exec(s, "COMMIT", "commit snapshot");
  if (!db_close(s) || !ok || s->diag.set) {
    fault(s);
    return 1;
  }
  if (adding) {
    printf("{\"checked\":%u,\"dependent_checks\":%u,\"rehashed\":%u,"
           "\"reused\":%u,\"laws\":%u,\"conversions\":%u,\"budgets\":%u}\n",
           s->m.checked_program, s->m.checked_program - s->submitted,
           s->rehashed, s->reused, s->laws, s->conversions, s->budgets);
  } else if (renaming || copying) puts("{\"ok\":true}");
  return 0;
}

int db_command(int argc, char **argv) {
  const char *path = "parley.db";
  int i = 1;
  if (argc > 3 && !strcmp(argv[1], "--db")) {
    path = argv[2];
    i = 3;
  }
  if (i >= argc) return -1;
  const char *op = argv[i++];
  const char *verbs[] = {"add", "rename", "type", "find", "callers", "dependents",
                         "refs", "export", "import", "why"};
  unsigned j = 0;
  while (j < sizeof verbs / sizeof *verbs && strcmp(verbs[j], op)) ++j;
  if (j == sizeof verbs / sizeof *verbs || argc - i != 1 + !strcmp(op, "rename")) return -1;
  if (!strcmp(op, "why")) {
    const DbHelp *help = db_help(argv[i]);
    fputs("{\"code\":", stdout);
    db_json(stdout, argv[i]);
    fputs(",\"detail\":", stdout);
    db_json(stdout, help->detail);
    fputs(",\"hint\":", stdout);
    db_json(stdout, help->hint);
    puts("}");
  } else {
    Store s = {0};
    s.op = op;
    s.subject = path;
    arena_init(&s.arena, (size_t)1 << 30);
    int status = run(&s, path, argv[i], argv[i + 1]);
    arena_release(&s.arena);
    if (status) return status;
  }
  if (fflush(stdout) || ferror(stdout)) {
    fputs("langc: IO: cannot write storage output\n", stderr);
    return 2;
  }
  return 0;
}
