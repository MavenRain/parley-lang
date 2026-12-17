/* The public CLI, stored graphs and mock launchers for the S9 and S10 gates. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "sqlite3.h"

#define CLI "build/langc"
#define GUIDE "examples/skill/review.lang"
#define NODE "/opt/homebrew/bin/node"
#define DENO "/opt/homebrew/bin/deno"
#define RUN(status, ...) run(status, (char *const[]){__VA_ARGS__, NULL}, __LINE__, -1)
#define REQUIRE(x) check((x) != 0, #x, __LINE__)

static char dir[] = "build/agents.XXXXXX";
static char out[128], err[128], src[128], image[128], other[128];
static char result[2097152], fault[65536], saved[2097152];
static unsigned assertions, calls, refused, images, worlds, graphs, budgets;
static sqlite3 *json;
static const char *subject = "startup";
static const char *suite = "S9";

static void check(int ok, const char *what, int line) {
  if (!ok) {
    fprintf(stderr, "%s FAIL line %d in %s (%s), command %u, %s\n%.1600s%.800s\n",
            suite, line, subject, dir, calls, what, result, fault);
    exit(1);
  }
  ++assertions;
}

static void path(char *dst, const char *name) {
  int n = snprintf(dst, 128, "%s/%s", dir, name);
  REQUIRE(n > 0 && n < 128);
}

static void read_file(const char *file, char *buf, size_t cap) {
  FILE *stream = fopen(file, "rb");
  REQUIRE(stream != NULL);
  size_t n = fread(buf, 1, cap, stream);
  REQUIRE(n < cap && !ferror(stream) && !fclose(stream));
  buf[n] = 0;
  REQUIRE(strlen(buf) == n);
}

static void write_file(const char *text, size_t len) {
  FILE *f = fopen(src, "wb");
  REQUIRE(f && fwrite(text, 1, len, f) == len && !fclose(f));
}

static void run(int expected, char *const args[], int line, int sink) {
  ++calls;
  pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (pid == 0) {
    if (!freopen(out, "wb", stdout) || !freopen(err, "wb", stderr)) _exit(125);
    if (sink >= 0 && dup2(sink, STDOUT_FILENO) == -1) _exit(125);
    execv(args[0], args);
    _exit(126);
  }
  int status;
  pid_t done;
  do { done = waitpid(pid, &status, 0); } while (done < 0 && errno == EINTR);
  REQUIRE(done == pid);
  read_file(out, result, sizeof result);
  read_file(err, fault, sizeof fault);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != expected) {
    fprintf(stderr, "expected %d, wait status %d, argv", expected, status);
    for (size_t i = 0; args[i]; ++i) fprintf(stderr, " %s", args[i]);
    fputc('\n', stderr);
    check(0, "exit status", line);
  }
}

/* Parse independently of the compiler's own JSON implementation. */
static void verify(const char *condition) {
  sqlite3_stmt *st = NULL;
  REQUIRE(sqlite3_prepare_v2(json, condition, -1, &st, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_bind_text(st, 1, result, -1, SQLITE_STATIC) == SQLITE_OK);
  if (sqlite3_bind_parameter_count(st) == 2)
    REQUIRE(sqlite3_bind_text(st, 2, saved, -1, SQLITE_STATIC) == SQLITE_OK);
  check(sqlite3_step(st) == SQLITE_ROW && sqlite3_column_int(st, 0) == 1, condition, __LINE__);
  REQUIRE(sqlite3_finalize(st) == SQLITE_OK);
}

static void counts(int success, unsigned parsed, unsigned typed, unsigned laws, unsigned entries) {
  char sql[1024];
  REQUIRE(strchr(result, '\n') && strchr(result, '\n')[1] == 0);
  verify("SELECT json_valid(?1) AND ?1->>'schema'='parley-check-v1' "
         "AND json_type(?1,'$.entries')='array' AND json_type(?1,'$.diagnostics')='array'");
  snprintf(sql, sizeof sql,
           "SELECT json_type(?1,'$.ok')='%s' AND ?1->>'$.counts.parsed'=%u "
           "AND ?1->>'$.counts.typed'=%u AND ?1->>'$.counts.laws_discharged'=%u "
           "AND json_array_length(?1,'$.entries')=%u AND json_array_length(?1,'$.diagnostics')=%u",
           success ? "true" : "false", parsed, typed, laws, entries, success ? 0 : 1);
  verify(sql);
  REQUIRE(success ? fault[0] == 0 : fault[0] != 0);
}

static void accepted(const char *file, unsigned parsed, unsigned typed, unsigned laws, unsigned entries) {
  subject = file;
  RUN(0, CLI, "check", "--json", (char *)file);
  counts(1, parsed, typed, laws, entries);
}

static void entry(unsigned i, const char *name, unsigned p, unsigned w) {
  char sql[512];
  snprintf(sql, sizeof sql,
    "SELECT value->>'kind'='entry' AND value->>'name'='%s' AND value->>'prompts'=%u "
    "AND value->>'wall_ms'=%u FROM json_each(?1,'$.entries') WHERE key=%u", name, p, w, i);
  verify(sql);
}

static void refused_file(const char *file, int status, const char *code, const char *def,
                         unsigned line, unsigned col, unsigned parsed, unsigned typed, unsigned laws) {
  char sql[1024];
  subject = file;
  RUN(status, CLI, "check", (char *)file);
  REQUIRE(!result[0] && !strncmp(fault, "langc: ", 7));
  strcpy(saved, fault);
  RUN(status, CLI, "check", "--json", (char *)file);
  REQUIRE(!strcmp(fault, saved));
  counts(0, parsed, typed, laws, 0);
  snprintf(sql, sizeof sql,
    "SELECT d->>'code'='%s' AND d->>'def'='%s' AND coalesce(d->>'line',0)=%u "
    "AND coalesce(d->>'col',0)=%u AND length(d->>'message')>0 AND length(d->>'hint')>12 "
    "AND d->>'hint' NOT LIKE 'Correct the reported constraint%%' "
    "FROM (SELECT ?1->'$.diagnostics[0]' AS d)", code, def, line, col);
  verify(sql);
  if (!line) verify("SELECT json_type(?1,'$.diagnostics[0].line')='null' "
                    "AND json_type(?1,'$.diagnostics[0].col')='null'");
  if (!strcmp(code, "PATH_END"))
    verify("SELECT ?1->>'$.diagnostics[0].hint'="
           "'Restore the required endpoint or supply a proof of the new path.'");
  strcpy(saved, result);
  RUN(status, CLI, "check", "--json", (char *)file);
  REQUIRE(!strcmp(result, saved));
  ++refused;
}

static void refuse_text(const char *text, const char *code, unsigned line, unsigned col) {
  write_file(text, strlen(text));
  refused_file(src, 1, code, "", line, col, 0, 0, 0);
}

static void format_file(const char *file);
static void check_graph(const char *file);

/* The checked-in expectations are also the oracle for JSON admission. */
static void corpus(void) {
  const struct { const char *dir; unsigned ok, refused; } suites[] = {
    {"parse", 0, 9}, {"check", 0, 19}, {"s2", 52, 71}, {"s4", 8, 49},
    {"s5", 5, 71}, {"s6", 3, 3}, {"s8", 4, 32}
  };
  for (size_t i = 0; i < sizeof suites / sizeof *suites; ++i) {
    unsigned admitted = 0, errors = 0;
    char file[256], name[128], code[64];
    snprintf(file, sizeof file, "test/%s/expect.txt", suites[i].dir);
    subject = file;
    FILE *cases = fopen(file, "r");
    REQUIRE(cases != NULL);
    int got;
    while ((got = fscanf(cases, "%127s %63s", name, code)) == 2) {
      if (!strcmp(suites[i].dir, "parse") && !strcmp(name, "deep.lang")) {
        char *p = saved;
        p += snprintf(p, sizeof saved, "def deep : Nat := ");
        memset(p, '(', 1100);
        p += 1100;
        *p++ = '1';
        memset(p, ')', 1100);
        p += 1100;
        *p++ = '\n';
        write_file(saved, (size_t)(p - saved));
        strcpy(file, src);
      } else snprintf(file, sizeof file, "test/%s/%s", suites[i].dir, name);
      int ok = !strcmp(code, "ok");
      RUN(!ok, CLI, "check", "--json", file);
      REQUIRE((fault[0] == 0) == ok);
      verify("SELECT json_valid(?1) AND ?1->>'schema'='parley-check-v1' "
             "AND ?1->>'$.counts.parsed'>=?1->>'$.counts.typed' "
             "AND ?1->>'$.counts.typed'>=?1->>'$.counts.laws_discharged'");
      if (ok) {
        ++admitted;
        verify("SELECT json_type(?1,'$.ok')='true' AND ?1->'diagnostics'='[]' "
               "AND json_type(?1,'$.entries')='array' AND NOT EXISTS "
               "(SELECT 1 FROM json_each(?1,'$.entries') WHERE value->>'kind' IS NOT 'entry' "
               "OR json_type(value,'$.prompts') IS NOT 'integer' "
               "OR json_type(value,'$.wall_ms') IS NOT 'integer' "
               "OR value->>'prompts' NOT BETWEEN 0 AND 64 OR value->>'wall_ms'<0)");
        check_graph(file);
      } else {
        char sql[640];
        REQUIRE(strspn(code, "ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == strlen(code));
        snprintf(sql, sizeof sql,
          "SELECT json_type(?1,'$.ok')='false' AND ?1->'entries'='[]' "
          "AND json_array_length(?1,'$.diagnostics')=1 AND d->>'code'='%s' "
          "AND length(d->>'message')>0 AND length(d->>'hint')>12 "
          "AND d->>'hint' NOT LIKE 'Correct the reported constraint%%' "
          "FROM (SELECT ?1->'$.diagnostics[0]' AS d)", code);
        verify(sql);
        if (!strncmp(code, "LEX_", 4) || !strncmp(code, "PARSE_", 6)) {
          strcpy(saved, fault);
          RUN(1, CLI, "fmt", file);
          REQUIRE(!result[0] && !strcmp(fault, saved));
        } else {
          strcpy(saved, result);
          format_file(file);
          RUN(1, CLI, "check", "--json", src);
          /* Only source coordinates may change on a semantic refusal. */
          verify("SELECT json_remove(?1,'$.diagnostics[0].line','$.diagnostics[0].col')="
                 "json_remove(?2,'$.diagnostics[0].line','$.diagnostics[0].col')");
        }
        ++errors;
      }
    }
    REQUIRE(got == EOF && feof(cases) && !ferror(cases) && !fclose(cases));
    subject = suites[i].dir;
    REQUIRE(admitted == suites[i].ok && errors == suites[i].refused);
    refused += errors;
  }
  refused_file("test/ir/tree.lang", 1, "REFUSE_RUNTIME_TREE", "tips", 2, 1, 1, 1, 0);
  refused_file("test/ir/closure.lang", 1, "REFUSE_RUNTIME_CLOSURE", "bad", 2, 1, 1, 1, 0);
}

static void diagnostics(void) {
  /* The legacy text sink displays only a prefix. Keep the actual identity
     in JSON even when the prefix itself is an earlier declaration. */
  const char *prefix = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789a";
  char text[2048], name[384];
  REQUIRE(strlen(prefix) == 63);
  snprintf(name, sizeof name, "%s%s%s%s%s", prefix, prefix, prefix, prefix, prefix);
  int n = snprintf(text, sizeof text, "def %s := 1\ndef %s :=\n)\n", prefix, name);
  write_file(text, (size_t)n);
  refused_file(src, 1, "PARSE_EXPECT", name, 3, 1, 0, 0, 0);
  n = snprintf(text, sizeof text, "def %s := 1\ndef %s := absent\n", prefix, name);
  write_file(text, (size_t)n);
  refused_file(src, 1, "NAME_UNKNOWN", name, 2, 1, 2, 1, 0);
  n = snprintf(text, sizeof text,
    "def %s := entry (inputLimits 0 (bytes 0)) (fun _ => done (exit \"ok\" Success))\n"
    "  def %s : Nat -> Entry := fun _ => %s\n", prefix, name, prefix);
  write_file(text, (size_t)n);
  refused_file(src, 1, "TASK_BOUND", name, 2, 3, 2, 2, 0);
  /* The input fits in 1 MiB but the repeated name in the generated
     cocell helpers exceeds the internal lexer limit. */
  char *q = saved;
  q += snprintf(q, sizeof saved, "def before := 1\ncocell ");
  memset(q, 'Z', 220000);
  q += 220000;
  q += snprintf(q, 128, " (A : Type 0) := start (reading : A) (press : ");
  memset(q, 'Z', 220000);
  q += 220000;
  memcpy(q, " A)\n", 4);
  write_file(saved, (size_t)(q - saved) + 4);
  refused_file(src, 1, "LEX_LIMIT", "", 2, 1, 2, 1, 0);
  refused_file("test/s9/bad-law.lang", 1, "PATH_END", "bad", 3, 3, 4, 2, 1);
  refused_file("test/s9/bad-duplicate.lang", 1, "REFUSE_NAME", "twice", 3, 3, 3, 2, 1);
  refused_file("test/s9/bad-parse.lang", 1, "PARSE_EXPECT", "bad", 3, 1, 0, 0, 0);
  refused_file("test/s9/bad-unknown.lang", 1, "NAME_UNKNOWN", "nextValue", 2, 1, 3, 1, 0);
  refused_file("test/s9/bad-lex.lang", 1, "LEX_UTF8", "", 2, 16, 0, 0, 0);
  refused_file("test/s9/bad-bounds.lang", 1, "TASK_BOUND", "invalid", 3, 1, 3, 3, 1);
  refused_file("test/s8/bad-fuel.lang", 1, "TASK_BOUND", "bad", 6, 1, 6, 6, 0);
  refused_file("test/s6/time.lang", 1, "WASM_DEADLINE", "run", 4, 1, 4, 4, 0);
  refused_file("test/s6/memory.lang", 1, "WASM_RESERVE", "run", 3, 1, 3, 3, 0);
  refused_file("test/s6/demand.lang", 1, "REFUSE_RESIDUAL", "run", 3, 1, 2, 2, 0);
  refused_file("build/no-such-directory/\"\\\n\xff", 2, "IO", "", 0, 0, 0, 0, 0);
  REQUIRE(strstr(result, "\xef\xbf\xbd") != NULL);
  refuse_text("def n := 18446744073709551616", "LEX_NAT_RANGE", 1, 10);
  refuse_text("def a := 1\n  #", "LEX_CHAR", 2, 3);
  refuse_text("def x := 1x", "LEX_CHAR", 1, 11);
  refuse_text("def a := \"\\x\"", "LEX_TEXT", 1, 10);
  memset(saved, ' ', 1048577);
  write_file(saved, 1048577);
  refused_file(src, 2, "IO_SIZE", "", 0, 0, 0, 0, 0);
  RUN(2, CLI, "fmt", src);
  REQUIRE(!result[0] && strstr(fault, "IO_SIZE"));
}

static void outputs(void) {
  subject = "closed output";
  int fds[2];
  REQUIRE(pipe(fds) == 0 && !close(fds[0]));
  run(2, (char *const[]){CLI, "fmt", GUIDE, NULL}, __LINE__, fds[1]);
  REQUIRE(!result[0] && strstr(fault, "langc: IO:"));
  run(2, (char *const[]){CLI, "check", "--json", GUIDE, NULL}, __LINE__, fds[1]);
  REQUIRE(!result[0] && strstr(fault, "langc: IO:"));
  REQUIRE(!close(fds[1]));
  subject = "formatter hints";
  RUN(0, CLI, "why", "FMT_DIFF");
  verify("SELECT ?1->>'code'='FMT_DIFF' AND instr(?1->>'hint','langc fmt')>0");
  RUN(0, CLI, "why", "FMT_SIZE");
  verify("SELECT ?1->>'code'='FMT_SIZE' AND instr(?1->>'hint','1 MiB')>0");
  RUN(0, CLI, "why", "FMT_DEPTH");
  verify("SELECT ?1->>'code'='FMT_DEPTH' AND instr(?1->>'hint','nesting')>0");
}

static void usage(void) {
#define USAGE(...) do { RUN(2, CLI, __VA_ARGS__); REQUIRE(!result[0] && strstr(fault, "USAGE")); } while (0)
  USAGE("check", "--json");
  USAGE("check", "--json", "--json");
  USAGE("check", GUIDE, "--json");
  USAGE("check", "--json", GUIDE, GUIDE);
  USAGE("fmt", "--check");
  USAGE("fmt", "--check", "--check");
  USAGE("fmt", GUIDE, "--check");
  USAGE("fmt", "--json", GUIDE);
  USAGE("check", "--check", GUIDE);
  USAGE("eval", "--json", GUIDE);
  USAGE("--db", src, "fmt", GUIDE);
  USAGE("--db", src, "check", "--json", GUIDE);
#undef USAGE
  RUN(0, CLI, "mock", "test/s5/entry.lang", "maxEcho", "test/s5/empty.world", "--json");
  REQUIRE(!strcmp(result, "exit \"--json\" Success\n") && !fault[0]);
  RUN(0, CLI, "mock", "test/s5/entry.lang", "maxEcho", "test/s5/empty.world", "--check");
  REQUIRE(!strcmp(result, "exit \"--check\" Success\n") && !fault[0]);
}

static void progress(void) {
  accepted("test/s9/progress.lang", 8, 7, 3, 2);
  REQUIRE(!strcmp(result,
    "{\"schema\":\"parley-check-v1\",\"ok\":true,"
    "\"counts\":{\"parsed\":8,\"typed\":7,\"laws_discharged\":3},"
    "\"entries\":[{\"kind\":\"entry\",\"name\":\"body\",\"prompts\":0,\"wall_ms\":20002},"
    "{\"kind\":\"entry\",\"name\":\"other\",\"prompts\":0,\"wall_ms\":20002}],"
    "\"diagnostics\":[]}\n"));
  RUN(0, CLI, "check", "test/s9/progress.lang");
  REQUIRE(!strcmp(result, "ok\n") && !fault[0]);
  accepted("test/s9/fields.lang", 3, 2, 1, 0);
  accepted("test/s9/spelling.lang", 7, 7, 3, 0);
  accepted("test/s5/paths.lang", 15, 15, 12, 0);
  accepted("test/s8/legacy.lang", 6, 6, 1, 0);
  accepted("test/s8/dialog.lang", 13, 13, 4, 0);
  accepted("test/s5/entry.lang", 14, 14, 1, 5);
  entry(0, "start", 1, 20031);
  entry(1, "emptyCostsMore", 1, 20031);
  entry(2, "echo", 0, 20012);
  entry(3, "maxEcho", 0, 4214370);
  entry(4, "each", 2, 20050);
  subject = "test/s6/boundaries.lang";
  RUN(0, CLI, "check", "--json", "test/s6/boundaries.lang");
  entry(0, "full", 64, 20898);
  write_file("", 0);
  accepted(src, 0, 0, 0, 0);
}

static void format_file(const char *file) {
  subject = file;
  RUN(0, CLI, "fmt", (char *)file);
  REQUIRE(!fault[0] && result[0]);
  write_file(result, strlen(result));
  RUN(0, CLI, "fmt", "--check", src);
  REQUIRE(!result[0] && !fault[0]);
}

static void spelling(void) {
  subject = "spelling";
  RUN(0, CLI, "fmt", "test/s9/spelling.lang");
  read_file("test/s9/spelling.golden", saved, sizeof saved);
  REQUIRE(!strcmp(result, saved) && !fault[0]);
  RUN(1, CLI, "fmt", "--check", "test/s9/spelling.lang");
  REQUIRE(!result[0] && strstr(fault, "FMT_DIFF"));
  RUN(0, CLI, "fmt", "--check", "test/s9/spelling.golden");
  REQUIRE(!result[0] && !fault[0]);
  RUN(0, CLI, "fmt", "--check", GUIDE);
  RUN(0, CLI, "fmt", "test/s9/bad-law.lang");
  REQUIRE(strstr(result, "def bad : Path Prompt"));
  RUN(1, CLI, "fmt", "test/s9/bad-parse.lang");
  REQUIRE(!result[0] && strstr(fault, "PARSE_EXPECT"));
  RUN(1, CLI, "fmt", "test/s9/bad-lex.lang");
  REQUIRE(!result[0] && strstr(fault, "LEX_UTF8"));
  RUN(0, CLI, "fmt", "test/s8/turns.lang");
  REQUIRE(strstr(result, "def loop := dialog next unit\n"));
  REQUIRE(strstr(result, "def journal := watchDialog bot a cap 3 loop startEvents collect finish\n"));
  REQUIRE(strstr(result, "def double := converse bot a cap 2 loop\n"));
  RUN(0, CLI, "fmt", "test/s8/legacy.lang");
  REQUIRE(strstr(result, "def step := dialog 7\n"));
  REQUIRE(strstr(result, "def watchDialog := converse\n"));
  REQUIRE(strstr(result, "def Dialog := Nat\n"));
}

static void identical(const char *a, const char *b) {
  read_file(a, saved, sizeof saved);
  read_file(b, result, sizeof result);
  REQUIRE(!strcmp(saved, result));
}

/* SAVED is the successful report. Read the names directly from its array. */
static void check_budgets(const char *file) {
  sqlite3_stmt *rows = NULL;
  const char *sql = "SELECT value->>'name', "
                    "printf('P=%d W=%dms',value->>'prompts',value->>'wall_ms')||char(10), "
                    "count(*) OVER (PARTITION BY value->>'name') FROM json_each(?1,'$.entries')";
  REQUIRE(sqlite3_prepare_v2(json, sql, -1, &rows, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_bind_text(rows, 1, saved, -1, SQLITE_STATIC) == SQLITE_OK);
  int rc;
  while ((rc = sqlite3_step(rows)) == SQLITE_ROW) {
    const char *name = (const char *)sqlite3_column_text(rows, 0);
    const char *expected = (const char *)sqlite3_column_text(rows, 1);
    REQUIRE(name && *name && expected && sqlite3_column_int(rows, 2) == 1);
    RUN(0, CLI, "bounds", (char *)file, (char *)name);
    REQUIRE(!strcmp(result, expected) && !fault[0]);
    ++budgets;
  }
  REQUIRE(rc == SQLITE_DONE && sqlite3_finalize(rows) == SQLITE_OK);
}

static sqlite3 *open_pair(const char *left, const char *right) {
  sqlite3 *db = NULL;
  REQUIRE(sqlite3_open_v2(left, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK);
  char *attach = sqlite3_mprintf("ATTACH %Q AS printed", right);
  REQUIRE(attach && sqlite3_exec(db, attach, NULL, NULL, NULL) == SQLITE_OK);
  sqlite3_free(attach);
  return db;
}

static void compare_tables(sqlite3 *db);

/* RESULT contains the successful report on FILE. */
static void check_graph(const char *file) {
  char left[128], right[128];
  path(left, "before.db");
  path(right, "after.db");
  strcpy(saved, result);
  format_file(file);
  RUN(0, CLI, "check", "--json", src);
  REQUIRE(!strcmp(result, saved));
  RUN(0, CLI, "--db", left, "add", (char *)file);
  RUN(0, CLI, "--db", right, "add", src);
  sqlite3 *db = open_pair(left, right);
  /* Format 1 tags distinguish source definitions (01), cells (02) and
     cocells (03). Each cocell also stores its generated bisimulation law.
     Count by binding, since distinct names can share the same key. */
  sqlite3_stmt *laws = NULL;
  const char *count =
    "SELECT count(*)=(?1->>'$.counts.parsed') "
    "AND count(*) FILTER (WHERE tag=x'0101')=(?1->>'$.counts.typed') "
    "AND count(owner) FILTER (WHERE tag=x'0101')=(?1->>'$.counts.laws_discharged') "
    "AND count(owner)=(?1->>'$.counts.laws_discharged')+count(*) FILTER (WHERE tag=x'0103') "
    "AND count(owner)=(?2->>'laws') FROM ("
    "SELECT substr(d.core,1,2) AS tag,l.owner FROM main.name n JOIN main.def d ON n.key=d.key "
    "LEFT JOIN main.law l ON n.key=l.owner WHERE n.namespace='program')";
  REQUIRE(sqlite3_prepare_v2(db, count, -1, &laws, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_bind_text(laws, 1, saved, -1, SQLITE_STATIC) == SQLITE_OK);
  REQUIRE(sqlite3_bind_text(laws, 2, result, -1, SQLITE_STATIC) == SQLITE_OK);
  REQUIRE(sqlite3_step(laws) == SQLITE_ROW && sqlite3_column_int(laws, 0) == 1);
  REQUIRE(sqlite3_finalize(laws) == SQLITE_OK);
  compare_tables(db);
  REQUIRE(!unlink(left) && !unlink(right));
  check_budgets(file);
  ++graphs;
}

static void compare_tables(sqlite3 *db) {
  const char *tables[] = {"name", "def", "member", "law", "link", "dep", "state", "obligation"};
  for (size_t i = 0; i < sizeof tables / sizeof *tables; ++i) {
    sqlite3_stmt *st = NULL;
    char sql[320];
    const char *t = tables[i];
    snprintf(sql, sizeof sql, "SELECT EXISTS(SELECT * FROM main.%s EXCEPT SELECT * FROM printed.%s)"
             " OR EXISTS(SELECT * FROM printed.%s EXCEPT SELECT * FROM main.%s)", t, t, t, t);
    REQUIRE(sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK);
    check(sqlite3_step(st) == SQLITE_ROW && !sqlite3_column_int(st, 0), t, __LINE__);
    REQUIRE(sqlite3_finalize(st) == SQLITE_OK);
  }
  REQUIRE(sqlite3_close(db) == SQLITE_OK);
}

static void observations(void) {
  static const struct { char *file, *name; } values[] = {
    {"test/s9/spelling.lang", "sample"}, {"test/s9/fields.lang", "data"},
    {"test/s2/ua-swap.lang", NULL}, {"examples/cells.lang", NULL},
    {"examples/sigma.lang", "offered"}, {"test/s4/text.lang", "escaped"},
    {"test/s4/decode.lang", "tooDeep"}, {"test/s5/paths.lang", "projected"},
    {"test/s5/entry.lang", NULL}, {"test/s8/legacy.lang", "watchDialog"},
    {"test/s8/dialog.lang", "secondTurn"}, {"test/s9/progress.lang", NULL},
    {GUIDE, NULL}, {"test/s8/turns.lang", NULL}
  };
  for (size_t i = 0; i < sizeof values / sizeof *values; ++i) {
    char *file = values[i].file;
    subject = file;
    RUN(0, CLI, "check", "--json", file);
    check_graph(file);
    if (values[i].name) {
      RUN(0, CLI, "eval", file, values[i].name);
      strcpy(saved, result);
      RUN(0, CLI, "eval", src, values[i].name);
      REQUIRE(!strcmp(result, saved));
    }
  }
}

static void build_pair(char *file, char *name, unsigned p, unsigned w) {
  format_file(file);
  char sql[320];
  snprintf(sql, sizeof sql,
    "SELECT count(*)=1 FROM json_each(?1,'$.entries') WHERE value->>'name'='%s' "
    "AND value->>'prompts'=%u AND value->>'wall_ms'=%u", name, p, w);
  RUN(0, CLI, "check", "--json", file);
  verify(sql);
  strcpy(saved, result);
  RUN(0, CLI, "check", "--json", src);
  REQUIRE(!strcmp(result, saved));
  char bounds[80];
  snprintf(bounds, sizeof bounds, "P=%u W=%ums\n", p, w);
  RUN(0, CLI, "bounds", file, name);
  REQUIRE(!strcmp(result, bounds) && !fault[0]);
  RUN(0, CLI, "bounds", src, name);
  REQUIRE(!strcmp(result, bounds) && !fault[0]);
  RUN(0, CLI, "build", file, "--entry", name, "-o", image);
  RUN(0, CLI, "build", src, "--entry", name, "-o", other);
  identical(image, other);
  RUN(0, CLI, "scan", src, name, image);
  REQUIRE(!strcmp(result, "ok\n"));
  REQUIRE(!unlink(other));
  ++images;
}

static void compare_run(char *file, char *name, char *world, unsigned p, unsigned w,
                        int status, const char *expected) {
  char bounds[80], answer[256], grant[384];
  snprintf(bounds, sizeof bounds, "P=%u W=%ums\n", p, w);
  snprintf(answer, sizeof answer, "exit \"%s\" %s\n", expected, status ? "HandledFailure" : "Success");
  snprintf(grant, sizeof grant, "--allow-read=%s,%s", image, world);
  RUN(0, CLI, "mock", file, name, world);
  REQUIRE(!strcmp(answer, result) && !fault[0]);
  RUN(0, CLI, "mock", src, name, world);
  REQUIRE(!strcmp(answer, result) && !fault[0]);
  RUN(status, NODE, "--experimental-wasm-jspi", image, "--mock", world);
  REQUIRE(!strcmp(result, expected) && !strcmp(fault, bounds));
  RUN(status, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", grant, image, "--mock", world);
  REQUIRE(!strcmp(result, expected) && !strcmp(fault, bounds));
  ++worlds;
}

/* Each grade extends the previous one. Check the actual Markdown examples
   and require each block to come from the program used for the mocks. */
static void skill(void) {
  const struct { const char *name; unsigned defs, prompts, ms; } grades[] = {
    {"one", 12, 1, 20021}, {"retry", 16, 2, 20040}, {"fanOut", 19, 2, 20040},
    {"race", 20, 2, 20040}, {"chat", 27, 2, 20040}
  };
  char combined[8192], guide[8192];
  size_t used = 0;
  const char fence[] = "```parley\n";
  subject = "SKILL.md";
  read_file(GUIDE, guide, sizeof guide);
  read_file(subject, saved, sizeof saved);
  char *cursor = saved;
  for (unsigned i = 0; i < sizeof grades / sizeof *grades; ++i) {
    subject = grades[i].name;
    char *start = strstr(cursor, fence);
    REQUIRE(start != NULL);
    start += sizeof fence - 1;
    char *end = strstr(start, "```");
    REQUIRE(end && end > start && end[-1] == '\n');
    *end = 0;
    cursor = end + 3;
    REQUIRE(strstr(guide, start) && strlen(start) <= sizeof combined - used);
    memcpy(combined + used, start, strlen(start));
    used += strlen(start);
    write_file(combined, used);
    accepted(src, grades[i].defs, grades[i].defs, 0, i + 1);
    entry(i, grades[i].name, grades[i].prompts, grades[i].ms);
    RUN(0, CLI, "fmt", "--check", src);
  }
  REQUIRE(!strstr(cursor, fence));
}

static void workflows(void) {
  FILE *rows = fopen("test/s9/guide.txt", "r");
  REQUIRE(rows != NULL);
  char line[256], name[64], last[64] = "", schedule[64], world[128], answer[64];
  unsigned index = 0, p, w;
  int status;
  while (fgets(line, sizeof line, rows)) {
    if (line[0] == '#') continue;
    REQUIRE(sscanf(line, "%63s %u %u %63s %d %63s", name, &p, &w, schedule, &status, answer) == 6);
    if (strcmp(last, name)) {
      if (last[0]) REQUIRE(!unlink(image));
      build_pair(GUIDE, name, p, w);
      strcpy(last, name);
      ++index;
    }
    accepted(GUIDE, 39, 39, 4, 5);
    entry(index - 1u, name, p, w);
    snprintf(world, sizeof world, "test/s9/%s.world", schedule);
    compare_run(GUIDE, name, world, p, w, status, answer);
  }
  REQUIRE(!ferror(rows) && !fclose(rows) && index == 5 && worlds == 14);
  REQUIRE(!unlink(image));
  build_pair("test/s8/turns.lang", "twice", 2, 20040);
  compare_run("test/s8/turns.lang", "twice", "test/s8/two.world", 2, 20040, 0, "水🚲");
  REQUIRE(!unlink(image));
  build_pair("test/s8/turns.lang", "startLog", 3, 20059);
  compare_run("test/s8/turns.lang", "startLog", "test/s8/two.world", 3, 20059, 0, "tool");
  REQUIRE(!unlink(image));
  build_pair("test/s6/workflows.lang", "lRace", 3, 20059);
  compare_run("test/s6/workflows.lang", "lRace", "test/s5/tie.world", 3, 20059, 1, "Denied");
  REQUIRE(!unlink(image));
}

static void port(const char *file, unsigned parsed, unsigned typed, unsigned laws, unsigned entries) {
  subject = file;
  RUN(0, CLI, "fmt", "--check", (char *)file);
  REQUIRE(!result[0] && !fault[0]);
  RUN(0, CLI, "check", (char *)file);
  REQUIRE(!strcmp(result, "ok\n") && !fault[0]);
  accepted(file, parsed, typed, laws, entries);
  check_graph(file);
}

static void rejected_port(char *file, const char *code, char *name, unsigned line,
                          unsigned parsed, unsigned typed, unsigned laws) {
  char db[128], before[128];
  path(db, "ports.db");
  path(before, "snapshot.db");
  subject = file;
  RUN(0, CLI, "fmt", "--check", file);
  REQUIRE(!result[0] && !fault[0]);
  refused_file(file, 1, code, name, line, 1, parsed, typed, laws);
  RUN(1, CLI, "build", file, "--entry", name, "-o", image);
  REQUIRE(!result[0] && strstr(fault, code));
  REQUIRE(access(image, F_OK) == -1 && errno == ENOENT);

  /* Try a whole batch against an existing program, then compare every
     table to a verified snapshot. No prefix of the batch may survive. */
  RUN(0, CLI, "--db", db, "add", "test/s10/compare.lang");
  RUN(0, CLI, "--db", db, "export", before);
  RUN(1, CLI, "--db", db, "add", file);
  REQUIRE(!result[0] && strstr(fault, code));
  compare_tables(open_pair(db, before));
  REQUIRE(!unlink(before) && !unlink(db));
}

static void ports(void) {
  char *sections = "examples/ports/sections.lang";
  port("examples/ports/audit.lang", 86, 80, 6, 1);
  port(sections, 79, 77, 6, 1);
  port("examples/ports/panel.lang", 58, 55, 6, 1);
  port("examples/ports/context.lang", 85, 77, 7, 1);
  port("examples/ports/controls.lang", 51, 50, 6, 4);
  port("test/s10/compare.lang", 12, 12, 3, 4);
  rejected_port("test/s10/dynamic.lang", "WASM_RESERVE", "ordered", 3, 2, 2, 0);
  rejected_port("test/s10/open-codec.lang", "REFUSE_RESIDUAL", "openCodec", 4, 3, 2, 0);

  read_file(sections, saved, sizeof saved);
  size_t len = strlen(saved);
  unsigned line = 2;
  for (size_t i = 0; i < len; ++i) line += saved[i] == '\n';
  read_file("test/s10/unsplit.part", saved + len, sizeof saved - len);
  write_file(saved, strlen(saved));
  rejected_port(src, "TASK_BOUND", "allSections", line, 80, 78, 6);
}

int main(int argc, char **argv) {
  int s10 = argc == 2 && !strcmp(argv[1], "ports");
  if (!s10 && argc != 1) return 2;
  if (s10) suite = "S10";
  REQUIRE(mkdtemp(dir) != NULL);
  path(out, "stdout");
  path(err, "stderr");
  path(src, "canonical.lang");
  path(image, "before.mjs");
  path(other, "after.mjs");
  REQUIRE(sqlite3_open(":memory:", &json) == SQLITE_OK);
  if (s10) ports();
  else {
    progress();
    outputs();
    skill();
    diagnostics();
    corpus();
    spelling();
    usage();
    observations();
    workflows();
  }
  subject = "cleanup";
  REQUIRE(sqlite3_close(json) == SQLITE_OK);
  REQUIRE(!unlink(src) && !unlink(out) && !unlink(err) && !rmdir(dir));
  if (s10) {
    printf("S10 CLI: %u commands, %u JSON refusals with rollback, %u graph pairs, "
           "%u bounds, %u assertions, zero live prompts\n", calls, refused, graphs, budgets, assertions);
    return 0;
  }
  printf("S9 CLI: %u commands, %u JSON refusals, %u graph pairs, %u bounds, %u image pairs, "
         "%u runs per engine, %u assertions, zero live prompts\n",
         calls, refused, graphs, budgets, images, worlds, assertions);
  return 0;
}
