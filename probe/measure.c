/* One closed, bounded evidence file on stdin. No graph, log or network. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <string.h>

#define VERSION "parley-measure-v1"
#define MAX_BYTES 3072
#define MAX_ROWS 64
#define MAX_FIELDS 6
#define FIRST_ROW 5

enum Source { TRAFFIC, PAYMENTS, ADOPTION, SOURCES };
enum Coverage { MISSING, PARTIAL, COMPLETE };
static const char *const sources[] = {"traffic", "payments", "adoption"};
static const char *const coverage[] = {"missing", "partial", "complete"};

typedef struct {
  enum Source source;
  const char *time, *kind, *decision;
  unsigned id, subject, reference;
  int ignored, first;
} Row;

typedef struct {
  const char *mode, *start, *end;
  enum Coverage scope[SOURCES];
  Row rows[MAX_ROWS];
  unsigned n, attempts, requests, settlements, projects;
} Report;

static int same(const char *a, const char *b) {
  return strcmp(a, b) == 0;
}

/* Split only at single spaces. Zero denotes an absent or unterminated line. */
static int fields(char **cursor, char **words) {
  char *p = *cursor, *end = strchr(p, '\n');
  if (!end) return 0;
  *end = 0;
  *cursor = end + 1;
  int n = 0;
  for (;;) {
    if (!*p || *p == ' ' || n == MAX_FIELDS) return -1;
    words[n++] = p;
    p = strchr(p, ' ');
    if (!p) return n;
    *p++ = 0;
  }
}

/* All callers request at most four digits. */
static unsigned digits(const char *p, size_t n) {
  unsigned v = 0;
  for (size_t i = 0; i < n; ++i) {
    if (p[i] < '0' || p[i] > '9') return 10000;
    v = 10 * v + (unsigned)(p[i] - '0');
  }
  return v;
}

static unsigned key(const char *s) {
  size_t n = strlen(s);
  if (n == 0 || n > 4 || *s == '0') return 0;
  unsigned v = digits(s, n);
  return v < 10000 ? v : 0;
}

/* Canonical UTC minutes compare in chronological order as ASCII. */
static int instant(const char *s) {
  static const unsigned days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (strlen(s) != 17 || s[4] != '-' || s[7] != '-' || s[10] != 'T' ||
      s[13] != ':' || s[16] != 'Z') return 0;
  unsigned y = digits(s, 4), m = digits(s + 5, 2), d = digits(s + 8, 2);
  if (!y || y > 9999 || !m || m > 12 || !d) return 0;
  int leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
  return d <= days[m] + (m == 2 && leap) &&
         digits(s + 11, 2) < 24 && digits(s + 14, 2) < 60;
}

static int valid_kind(enum Source source, const char *s) {
  switch (source) {
    case TRAFFIC:
      return same(s, "agent") || same(s, "human") || same(s, "unknown");
    case PAYMENTS:
      return same(s, "settled") || same(s, "pending") || same(s, "failed") ||
             same(s, "reversed") || same(s, "quote") || same(s, "receipt");
    case ADOPTION:
      return same(s, "used") || same(s, "installed") || same(s, "interest");
    case SOURCES: return 0;
  }
  return 0;
}

/* Only the first eligible occurrence of a subject gets a new request or
   project. A payment's record key is itself the settlement identity. */
static void credit(Report *r, Row *row, unsigned prior) {
  row->decision = row->kind;
  if (same(row->kind, "agent")) {
    ++r->attempts;
    if (!prior) ++r->requests;
    row->decision = prior ? "attempt" : "request+attempt";
  } else if (same(row->kind, "used")) {
    if (!prior) ++r->projects;
    row->decision = prior ? "repeat-use" : "project";
  } else {
    if (same(row->kind, "settled")) {
      ++r->settlements;
      row->decision = "settlement";
    }
    return;
  }
  row->first = !prior;
  row->reference = prior;
}

static const char *record(Report *r, char **w, int n) {
  if (n != 5 && n != 6) return "row";
  Row *row = &r->rows[r->n];
  row->time = w[0];
  const char *origin = w[1];
  if (same(w[2], "traffic")) row->source = TRAFFIC;
  else if (same(w[2], "payments")) row->source = PAYMENTS;
  else if (same(w[2], "adoption")) row->source = ADOPTION;
  else return "row";
  if (n != (row->source == PAYMENTS ? 5 : 6)) return "row";
  row->kind = w[n - 1];
  row->id = key(w[3]);
  if (n == 6) row->subject = key(w[4]);
  if (!instant(row->time) || !row->id || (n == 6 && !row->subject) ||
      !valid_kind(row->source, row->kind)) return "row";

  if (same(origin, "test") || same(origin, "example")) {
    row->ignored = 1;
    row->decision = origin;
    return NULL;
  }
  if (!same(origin, "evidence") && !same(origin, "sample")) return "row";
  if (same(origin, "evidence") != same(r->mode, "review") ||
      r->scope[row->source] == MISSING) return "source";

  /* Check the whole extract for inconsistent copies, even across a
     window boundary. Only in-window credits can establish a subject. */
  unsigned prior = 0;
  for (unsigned i = 0; i < r->n; ++i) {
    const Row *p = &r->rows[i];
    if (p->ignored || p->source != row->source) continue;
    if (p->id == row->id) {
      if (p->subject != row->subject || !same(p->time, row->time) ||
          !same(p->kind, row->kind)) return "conflict";
      row->decision = "duplicate";
      row->reference = FIRST_ROW + i;
      return NULL;
    }
    if (p->first && p->subject == row->subject) prior = FIRST_ROW + i;
  }
  if (strcmp(row->time, r->start) < 0 || strcmp(row->time, r->end) >= 0)
    row->decision = "outside";
  else
    credit(r, row, prior);
  return NULL;
}

static int reject(const char *reason, unsigned line) {
  fprintf(stderr, "measure: %s at line %u\n", reason, line);
  return 1;
}

static int parse(Report *r, char *input) {
  char *w[MAX_FIELDS];
  if (fields(&input, w) != 4 || !same(w[0], VERSION) ||
      (!same(w[1], "review") && !same(w[1], "fixture")) ||
      !instant(w[2]) || !instant(w[3]) || strcmp(w[2], w[3]) >= 0)
    return reject("header", 1);
  r->mode = w[1];
  r->start = w[2];
  r->end = w[3];
  for (unsigned i = 0; i < SOURCES; ++i) {
    if (fields(&input, w) != 2 || !same(w[0], sources[i]))
      return reject("coverage", i + 2);
    if (same(w[1], "missing")) r->scope[i] = MISSING;
    else if (same(w[1], "partial")) r->scope[i] = PARTIAL;
    else if (same(w[1], "complete")) r->scope[i] = COMPLETE;
    else return reject("coverage", i + 2);
  }
  for (;;) {
    unsigned line = FIRST_ROW + r->n;
    int n = fields(&input, w);
    if (!n || (n > 0 && same(w[0], "end"))) {
      if (n != 2 || *input || (r->n ? key(w[1]) != r->n : !same(w[1], "0")))
        return reject("end", line);
      return 0;
    }
    if (r->n == MAX_ROWS) return reject("limit", line);
    const char *reason = record(r, w, n);
    if (reason) return reject(reason, line);
    ++r->n;
  }
}

static void metric(const char *name, enum Coverage scope, unsigned value) {
  printf("%s %s seen=", name, coverage[scope]);
  if (scope == MISSING) printf("unknown");
  else printf("%u", value);
  if (scope == COMPLETE) printf(" total=%u\n", value);
  else printf(" total=unknown\n");
}

static void display(const Report *r) {
  printf(VERSION " %s %s %s\n", r->mode, r->start, r->end);
  for (unsigned i = 0; i < r->n; ++i) {
    const Row *row = &r->rows[i];
    printf("line %u %s", i + FIRST_ROW, row->decision);
    if (row->reference) printf(" %u", row->reference);
    putchar('\n');
  }
  printf("rows %u\n", r->n);
  metric("attempts", r->scope[TRAFFIC], r->attempts);
  metric("requests", r->scope[TRAFFIC], r->requests);
  metric("settlements", r->scope[PAYMENTS], r->settlements);
  metric("projects", r->scope[ADOPTION], r->projects);
}

static int error(const char *reason, int status) {
  fprintf(stderr, "measure: %s\n", reason);
  return status;
}

int main(int argc, char **argv) {
  (void)argv;
  if (argc != 1) return error("usage", 2);
  if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) return error("output", 2);
  char data[MAX_BYTES + 1];
  size_t n = fread(data, 1, sizeof data, stdin);
  if (ferror(stdin)) return error("input", 2);
  if (n > MAX_BYTES) return error("size", 1);
  for (size_t i = 0; i < n; ++i) {
    if (data[i] != '\n' && (data[i] < ' ' || data[i] > '~'))
      return error("encoding", 1);
  }
  data[n] = 0;
  Report report = {0};
  int status = parse(&report, data);
  if (status) return status;
  display(&report);
  if (fflush(stdout) || ferror(stdout)) return error("output", 2);
  return 0;
}
