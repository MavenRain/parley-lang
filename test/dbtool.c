/* Offline S3 acceptance checks. Run the real CLI in disposable directories.
   Test-only fail points live in a second binary linked to the same writer. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "sqlite3.h"

static char dir[] = "build/s3.XXXXXX";
static char db[256], src[256], copy[256], other[256], out[256], err[256];
static char result[1048576], fault[65536];
static int assertions, runs, refusals;
static unsigned modules;
static const char *current = "storage";

static void require(int ok, const char *label) {
  if (!ok) {
    fprintf(stderr, "S3 FAIL %s in %s (%s), command %d\n%s%s\n",
            label, current, dir, runs, result, fault);
    exit(1);
  }
  ++assertions;
}

static void file_path(char *dst, const char *file) {
  int n = snprintf(dst, 256, "%s/%s", dir, file);
  require(n > 0 && n < 256, "fixture name");
}

static void write_file(const char *file, const char *text) {
  FILE *f = fopen(file, "wb");
  require(f && fputs(text, f) >= 0 && !fclose(f), "fixture write");
}

static void read_file(const char *file, char *text, size_t cap) {
  FILE *f = fopen(file, "rb");
  require(f != NULL, "open output");
  size_t n = fread(text, 1, cap - 1u, f);
  require(!ferror(f) && feof(f) && !fclose(f), "capture whole output");
  text[n] = 0;
}

static void contains(const char *s, const char *word) {
  require(strstr(s, word) != NULL, word);
}

static void absent(const char *s, const char *word) {
  require(strstr(s, word) == NULL, word);
}

static void run(const char *mode, const char *path, const char *cmd, const char *arg,
                const char *arg2, const char *code) {
  int status;
  pid_t pid, done;
  ++runs;
  pid = fork();
  require(pid >= 0, "fork");
  if (pid == 0) {
    if (!freopen("/dev/null", "rb", stdin) || !freopen(out, "wb", stdout) ||
        !freopen(err, "wb", stderr)) _exit(126);
    if (mode) {
      execl("build/dbfail", "dbfail", mode, "--db", path, cmd, arg, arg2, (char *)NULL);
    } else {
      execl("build/langc", "langc", "--db", path, cmd, arg, arg2, (char *)NULL);
    }
    _exit(127);
  }
  do { done = waitpid(pid, &status, 0); } while (done < 0 && errno == EINTR);
  require(done == pid, "wait for driver");
  read_file(out, result, sizeof result);
  read_file(err, fault, sizeof fault);
  if (mode && !strcmp(mode, "crash")) {
    require(WIFEXITED(status) && WEXITSTATUS(status) == 86, "interrupted after a dirty write");
    return;
  }
  require(WIFEXITED(status) && WEXITSTATUS(status) == (code ? 1 : 0), cmd);
  if (code) {
    char key[100];
    snprintf(key, sizeof key, "\"code\":\"%s\"", code);
    contains(fault, key);
    contains(fault, "\"constraint\":\"");
    contains(fault, "\"hint\":\"");
    absent(fault, "\"hint\":\"\"");
    absent(fault, "Correct the reported constraint");
    require(result[0] == 0, "failure printed success");
    ++refusals;
  } else require(fault[0] == 0, "unexpected stderr");
}

static void add(const char *file, const char *code) {
  run(NULL, db, "add", file, NULL, code);
}

static void batch(const char *text, const char *code) {
  write_file(src, text);
  add(src, code);
  require(!unlink(src), "remove scratch");
}

static void query(const char *verb, const char *arg) {
  run(NULL, db, verb, arg, NULL, NULL);
}

static sqlite3 *open_db(const char *file) {
  sqlite3 *s = NULL;
  require(sqlite3_open_v2(file, &s, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK, "reopen database");
  require(sqlite3_exec(s, "PRAGMA foreign_keys=ON", NULL, NULL, NULL) == SQLITE_OK, "FK pragma");
  return s;
}

static void exec_sql(sqlite3 *s, const char *sql) {
  require(sqlite3_exec(s, sql, NULL, NULL, NULL) == SQLITE_OK, sql);
}

static void close_db(sqlite3 *s) {
  require(sqlite3_close(s) == SQLITE_OK, "close database");
}

static int scalar(sqlite3 *s, const char *sql) {
  sqlite3_stmt *st = NULL;
  require(sqlite3_prepare_v2(s, sql, -1, &st, NULL) == SQLITE_OK, sql);
  require(sqlite3_step(st) == SQLITE_ROW, sql);
  int value = sqlite3_column_int(st, 0);
  require(sqlite3_step(st) == SQLITE_DONE && sqlite3_finalize(st) == SQLITE_OK, sql);
  return value;
}

static void expect(const char *sql, int expected) {
  sqlite3 *s = open_db(db);
  require(scalar(s, sql) == expected, sql);
  close_db(s);
}

/* Compare every column of both graphs, including retained history and proofs. */
static void compare(const char *a, const char *b) {
  const char *tables[] = {"def", "name", "member", "dep", "link", "law", "obligation", "state"};
  sqlite3 *s = open_db(a);
  char *attach = sqlite3_mprintf("ATTACH %Q AS rhs", b);
  require(attach != NULL, "attach path");
  exec_sql(s, attach);
  sqlite3_free(attach);
  for (size_t i = 0; i < sizeof tables / sizeof *tables; ++i) {
    char sql[512];
    const char *t = tables[i];
    snprintf(sql, sizeof sql,
      "SELECT EXISTS(SELECT * FROM main.%s EXCEPT SELECT * FROM rhs.%s)"
      " OR EXISTS(SELECT * FROM rhs.%s EXCEPT SELECT * FROM main.%s)", t, t, t, t);
    require(!scalar(s, sql), t);
  }
  require(scalar(s, "SELECT count(*) FROM pragma_foreign_key_check") == 0, "foreign keys");
  close_db(s);
}

static void save(void) {
  if (unlink(copy)) require(errno == ENOENT, "discard old test copy");
  run(NULL, db, "export", copy, NULL, NULL);
  compare(db, copy);
}

static void fresh(void) {
  if (unlink(db)) require(errno == ENOENT, "remove previous fixture");
}

/* Rebuild the current view from source. History, revisions and slot
   numbers may differ, but each name must have the same bytes and key. */
static void rebuilt(const char *text) {
  if (unlink(other)) require(errno == ENOENT, "clear reference build");
  write_file(src, text);
  run(NULL, other, "add", src, NULL, NULL);
  require(!unlink(src), "remove reference source");
  sqlite3 *s = open_db(db);
  char *attach = sqlite3_mprintf("ATTACH %Q AS rhs", other);
  require(attach != NULL, "attach reference path");
  exec_sql(s, attach);
  sqlite3_free(attach);
  require(!scalar(s,
    "WITH a AS (SELECT name,key,core,type FROM main.name JOIN main.def USING(key)),"
    " b AS (SELECT name,key,core,type FROM rhs.name JOIN rhs.def USING(key))"
    " SELECT EXISTS(SELECT * FROM a EXCEPT SELECT * FROM b)"
    " OR EXISTS(SELECT * FROM b EXCEPT SELECT * FROM a)"), "fresh bytes and keys");
  close_db(s);
  require(!unlink(other), "remove reference build");
}

static void identity(void) {
  /* Equal content keys do not let a term of a distinct nominal
     family cross a conversion in a retained caller. */
  batch("cell Coin := heads | tails\ncell Shade := light | dark\n"
        "def pick : Coin := heads\ndef again : Coin := tails\n"
        "def also : Shade := light\ndef keep : Coin := pick\n"
        "def pickLaw : Path Coin keep heads := refl\n", NULL);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('Coin','Shade')", 1);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('pick','also')", 1);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('pick','again')", 2);
  save();
  batch("def wrong : Coin := light\n", "TYPE_MISMATCH");
  compare(db, copy);
  batch("def pick : Shade := light\n", "DB_REPAIR");
  contains(fault, "keep");
  compare(db, copy);
  batch("def pick : Shade := light\ndef keep : Shade := pick\n"
        "def pickLaw : Path Shade keep light := refl\n", NULL);
  query("type", "keep");
  contains(result, "\"type\":\"Shade\"");
  query("refs", "pick");
  contains(result, "\"Shade\"");
  absent(result, "\"Coin\"");
  fresh();
  batch("cell Coin := heads | tails\ncell Shade := light | dark\n"
        "def chosen : Type 0 := Coin\ndef keep : chosen := heads\n", NULL);
  save();
  batch("def chosen : Type 0 := Shade\n", "DB_CONVERSION");
  contains(fault, "keep");
  compare(db, copy);
  fresh();
  batch("cell Coin := heads | tails\ncell Shade := light | dark\n"
        "def chosen : Type 0 := Coin\ndef alias : Type 0 := chosen\n"
        "def stable : Path alias heads heads := refl\n", NULL);
  save();
  batch("def chosen : Type 0 := Shade\n", "DB_CONVERSION");
  contains(fault, "stable");
  contains(fault, "different family binding");
  compare(db, copy);
  fresh();
  add("test/s3/body.lang", NULL);
  expect("SELECT count(*) FROM def WHERE typeof(key)='blob' AND length(key)=48", 5);
  expect("SELECT count(*) FROM law WHERE length(statement)>0 AND length(proof)>0", 1);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('firstChoice','secondChoice')", 2);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('fromFirst','fromSecond')", 2);
  add("test/s3/alpha.lang", NULL);
  contains(result, "\"reused\":2");
  expect("SELECT count(*) FROM def", 5);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('firstChoice','choose')", 1);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('fromFirst','selected')", 1);
  save();
  run(NULL, other, "import", copy, NULL, NULL);
  compare(db, other);
  require(!unlink(other), "discard import");
  batch("def choose : Nat -> Nat -> Nat := fun (a b : Nat) => b\n", NULL);
  contains(result, "\"rehashed\":1");
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('fromFirst','selected')", 2);
  expect("SELECT count(DISTINCT key) FROM name WHERE name IN ('fromSecond','selected')", 1);
  save();
  add("test/s3/mutant.lang", "PATH_END");
  contains(fault, "frozen");
  compare(db, copy);
  fresh();
}

static void graph(void) {
  /* An independent 85-byte preimage with a 48-byte target, member 0,
     direct reference role and no erased premises. */
  batch("def seed := 1\ndef mirror : Nat := seed\n", NULL);
  expect("SELECT count(*) FROM name JOIN def USING(key) WHERE name='mirror'"
         " AND hex(core)='0101010000000A00000000020200"
         "6002A9D48339E8E2792BB65666A38317AF175EA4BAF3A1F1"
         "781D377ECDD5458918FE4F33B9CCF5CCCE7EF99F0775C79A0100'"
         " AND hex(type)='01010A00000000'"
         " AND hex(key)='4A94E475D7EC06D8D7F8E78CDE707024DC51FC3D88FB67F6"
         "A07490363BADFC01C6683A2019295221D19D99D8A1662CF9'", 1);
  fresh();
  add("test/s3/graph.lang", NULL);
  contains(result, "\"checked\":5");
  /* Generated independently with shasum -a 384 on the framed bytes. */
  expect("SELECT count(*) FROM name JOIN def USING(key) WHERE name='seed'"
         " AND hex(core)='0101010000000A0000000004000000000000000100'"
         " AND hex(type)='01010A00000000'"
         " AND hex(key)='6002A9D48339E8E2792BB65666A38317AF175EA4BAF3A1F1"
         "781D377ECDD5458918FE4F33B9CCF5CCCE7EF99F0775C79A'", 1);
  save();
  add("test/s3/change.lang", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":4");
  contains(result, "\"laws\":1");
  expect("SELECT count(*) FROM def", 10);
  expect("SELECT count(*) FROM def d JOIN name n ON n.key=d.key", 5);
  expect("SELECT EXISTS(SELECT 1 FROM dep WHERE kind='conversion')", 1);
  expect("SELECT count(*) FROM obligation WHERE kind='budget'", 8);
  expect("SELECT count(*) FROM law", 2);
  rebuilt("def seed := 2\ndef via : Nat := natSub seed 0\n"
          "def nextUp : Nat := natAdd via 1 fits\ndef far : Nat := natSub nextUp 0\n"
          "def stepLaw : Path (Prod Nat Flag) (pair (natSub far seed) (natLe seed via)) "
          "(pair 1 flagYes) := refl\n");
  save();
  batch("def seed : Flag := flagYes\n", "DB_REPAIR");
  contains(fault, "via");
  compare(db, copy);
  add("test/s3/shift.lang", "DB_REPAIR");
  compare(db, copy);
  add("test/s3/partial.lang", "DB_REPAIR");
  contains(fault, "nextUp");
  compare(db, copy);
  add("test/s3/repair.lang", NULL);
  contains(result, "\"checked\":5");
  query("type", "seed");
  contains(result, "\"type\":\"Flag\"");
  fresh();
}

static void queries(void) {
  query("why", "REFUSE_NAME");
  contains(result, "fresh");
  query("why", "TYPE_UNIVERSE");
  contains(result, "Type 1");
  query("why", "DB_REPAIR");
  contains(result, "same add file");
  add(src, "IO");
  contains(fault, "input.lang");
  contains(fault, "readable");
  fresh();
  batch("def root : Nat := 1\ndef dormant : Nat := root\n", NULL);
  save();
  batch("cell Extra := dormant\ndef root : Nat := 2\n", "REFUSE_NAME");
  contains(fault, "dormant");
  compare(db, copy);
  fresh();
  batch("def leaf : Nat := 7\n"
        "def middle : Nat := leaf\n"
        "def last : Nat := middle\n"
        "def take : Nat -> Nat := fun v => natSub v last\n", NULL);
  save();
  run(NULL, db, "rename", "middle", "center", NULL);
  expect("SELECT count(*) FROM def", 4);
  expect("SELECT count(*) FROM name WHERE name='middle'", 0);
  sqlite3 *s = open_db(db);
  char *attach = sqlite3_mprintf("ATTACH %Q AS old", copy);
  require(attach != NULL, "copy path");
  exec_sql(s, attach);
  sqlite3_free(attach);
  require(scalar(s, "SELECT count(*) FROM main.name n JOIN old.name o ON n.id=o.id"
                    " WHERE n.key=o.key") == 4, "rename changed keys");
  require(!scalar(s, "SELECT EXISTS(SELECT * FROM main.link EXCEPT SELECT * FROM old.link)"
                     " OR EXISTS(SELECT * FROM old.link EXCEPT SELECT * FROM main.link)"), "link rewrites");
  close_db(s);
  query("callers", "leaf");
  contains(result, "\"center\"");
  absent(result, "\"last\"");
  query("dependents", "leaf");
  contains(result, "\"center\"");
  contains(result, "\"last\"");
  contains(result, "\"take\"");
  absent(result, "\"leaf\"");
  query("refs", "center");
  contains(result, "\"leaf\"");
  absent(result, "\"last\"");
  query("callers", "center");
  contains(result, "\"last\"");
  absent(result, "\"leaf\"");
  query("type", "center");
  contains(result, "\"type\":\"Nat\"");
  query("find", "Nat -> Nat");
  contains(result, "\"take\"");
  absent(result, "\"last\"");
  query("find", "(x : Nat) -> Nat");
  contains(result, "\"take\"");
  run(NULL, db, "type", "middle", NULL, "DB_MISSING");
  run(NULL, db, "rename", "center", "take", "DB_NAME");
  run(NULL, db, "rename", "center", "Nat", "DB_NAME");
  run(NULL, db, "rename", "center", "two words", "DB_NAME");
  run(NULL, db, "rename", "center", "center", "DB_NAME");
  save();
  batch("def withSource : Nat := center\ndef after : Nat := withSource\n", NULL);
  query("dependents", "leaf");
  contains(result, "\"after\"");
  save();
  batch("def leaf : Nat := last\n", "DB_CYCLE");
  compare(db, copy);
  batch("def bad : Nat := notHere\n", "NAME_UNKNOWN");
  compare(db, copy);
  batch("def a : Nat := b\ndef b : Nat := 2\n", "REFUSE_REC");
  batch("def b : Nat := 1\ndef b : Nat := 2\n", "REFUSE_NAME");
  batch("def lie : Nat := flagNo\n", "TYPE_MISMATCH");
  compare(db, copy);
  fresh();
  batch("cell Chain (A : Type 0) := atEnd (item : A) | tick (more : Chain A)\n"
        "cell Ticket : Nat -> Type 0 := issued (number : Nat) : Ticket number\n"
        "cocell Counter (A : Type 0) := generate (observe : A) (next : Counter A)\n"
        "def selected : Ticket 3 := issued 3\n"
        "def ticketLaw : Path Nat (number selected) 3 := refl\n", NULL);
  query("type", "Ticket");
  contains(result, "Nat -> Type 0");
  query("find", "Nat -> Type 0");
  contains(result, "\"Ticket\"");
  absent(result, "\"Chain\"");
  query("find", "Type 0 -> Type 0");
  contains(result, "\"Chain\"");
  contains(result, "\"Counter\"");
  run(NULL, db, "rename", "Chain", "number", "DB_NAME");
  run(NULL, db, "rename", "Ticket", "Token", NULL);
  query("type", "selected");
  contains(result, "Token 3");
  query("find", "Token 3");
  contains(result, "\"selected\"");
  run(NULL, db, "rename", "Counter", "Stream", NULL);
  query("type", "Stream");
  contains(result, "Type 0");
  query("find", "Type 0 -> Type 0");
  contains(result, "\"Stream\"");
  absent(result, "\"Counter\"");
  save();
  fresh();
}

static void obligations(void) {
  add("test/s3/paths.lang", NULL);
  batch("def count : Nat := 2\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":2");
  contains(result, "\"laws\":2");
  rebuilt("def count : Nat := 2\n"
          "def byInterval : (x : Nat) -> Path (Prod Nat Nat) "
          "(pair count x) (pair count x) := fun x (i : I) => pair count x\n"
          "def byRefl : Path Nat count count := refl\n");
  batch("def fixed : Path Nat count 2 := fun (i : I) => count\n", NULL);
  save();
  batch("def count : Nat := 3\n", "PATH_END");
  contains(fault, "fixed");
  compare(db, copy);
  fresh();
  add("test/s3/conversion.lang", NULL);
  save();
  batch("def bound : Nat := 3\n", "DB_CONVERSION");
  contains(fault, "amount");
  compare(db, copy);
  batch("def bound : Nat := natSub 5 1\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":2");
  rebuilt("def slot : Fin 4 := 2\ndef bound : Nat := natSub 5 1\n"
          "def amount : Nat := finValue bound slot\n"
          "def slotLaw : Path (Prod Nat Flag) (pair amount (natEq bound 4)) "
          "(pair 2 flagYes) := refl\n");
  fresh();
  add("test/s3/pinned.lang", NULL);
  save();
  add("test/s3/change.lang", "PATH_END");
  contains(fault, "\"name\":\"frozen\"");
  contains(fault, "i1");
  compare(db, copy);
  query("why", "PATH_END");
  contains(result, "endpoint");
  contains(result, "\"detail\":\"");
  fresh();
  add("test/s3/alias.lang", NULL);
  save();
  batch("def word : Type 0 := Flag\n", "DB_CONVERSION");
  contains(fault, "selected");
  compare(db, copy);
  add("test/s3/equivalent.lang", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":2");
  fresh();
  batch("def amount : Nat := 1\n"
        "def equal : (x : Nat) -> Path (Prod Nat Flag) "
        "(pair (natSub amount amount) (natLe x x)) "
        "(pair 0 (natLe x x)) := fun x => refl\n", NULL);
  batch("def amount : Nat := 2\n", NULL);
  contains(result, "\"laws\":1");
  contains(result, "\"dependent_checks\":0");
  save();
  batch("def moved : Nat := 3\ndef amount : Nat := moved\n", NULL);
  contains(result, "\"rehashed\":1");
  query("callers", "moved");
  contains(result, "\"amount\"");
  fresh();
  add("test/s3/index.lang", NULL);
  save();
  batch("def width : Nat := 2\n", "FIN_RANGE");
  contains(fault, "\"name\":\"index\"");
  compare(db, copy);
  batch("def width : Nat := 4\n", "DB_REPAIR");
  contains(fault, "selected");
  compare(db, copy);
  fresh();
  batch("def price : Nat := 1\ndef room : AddFits price 1 := fits\n", NULL);
  save();
  batch("def price : Nat := 18446744073709551615\n", "REFUSE_TRAP");
  contains(fault, "room");
  compare(db, copy);
  fresh();
  add("test/s3/limit.lang", NULL);
  save();
  batch("def count : Nat := 1700\n", "REFUSE_HEAP");
  contains(fault, "bounded");
  compare(db, copy);
  batch("def count : Nat := 4\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":1");
  fresh();
}

static void capacity(void) {
  /* Exercise the production count checks with a limit of five. */
  run("capacity", db, "add", "test/s3/graph.lang", NULL, NULL);
  run("capacity", db, "add", "test/s3/change.lang", NULL, NULL);
  contains(result, "\"dependent_checks\":0");
  save();
  write_file(src, "def sixth : Nat := seed\n");
  run("capacity", db, "add", src, NULL, "DB_LIMIT");
  compare(db, copy);
  fresh();
  write_file(src, "cell TooMany := aa | bb | cc | dd | ee | ff\n");
  run("capacity", db, "add", src, NULL, "DB_LIMIT");
  expect("SELECT count(*) FROM sqlite_schema", 0);
  require(!unlink(src), "remove capacity source");
  fresh();
}

static void faults(void) {
  const char *modes[] = {"collision", "constraint", "full", "io", "interrupt", "crash"};
  const char *codes[] = {"DB_COLLISION", "DB_CONSTRAINT", "DB_FULL", "DB_IO", "DB_INTERRUPTED", NULL};
  char missing[256];
  file_path(missing, "missing/never/parley.db");
  run(NULL, missing, "add", "test/s3/graph.lang", NULL, "DB_OPEN");
  add("test/s3/graph.lang", NULL);
  save();
  run(NULL, db, "export", copy, NULL, "DB_CONFLICT");
  run(NULL, db, "import", copy, NULL, "DB_CONFLICT");
  compare(db, copy);
  run("cut", db, "export", other, NULL, "DB_INTERRUPTED");
  struct stat info;
  require(lstat(other, &info) == -1 && errno == ENOENT, "interrupted export published");
  run("cut", other, "import", copy, NULL, "DB_INTERRUPTED");
  require(lstat(other, &info) == -1 && errno == ENOENT, "interrupted import published");
  compare(db, copy);
  for (size_t i = 0; i < sizeof modes / sizeof *modes; ++i) {
    run(modes[i], db, "add", "test/s3/change.lang", NULL, codes[i]);
    if (!strcmp(modes[i], "io")) contains(fault, "commit snapshot");
    if (!strcmp(modes[i], "constraint")) contains(fault, "\"constraint\":\"injected foreign key");
    if (!strcmp(modes[i], "collision")) contains(fault, "via");
    compare(db, copy);
  }
  /* Reject empty and :memory: snapshot destinations up front with DB_OPEN. */
  run(NULL, db, "export", ":memory:", NULL, "DB_OPEN");
  run(NULL, db, "export", "", NULL, "DB_OPEN");
  run(NULL, ":memory:", "import", copy, NULL, "DB_OPEN");
  run(NULL, "", "import", copy, NULL, "DB_OPEN");
  require(lstat(":memory:", &info) == -1 && errno == ENOENT, "literal :memory: created");
  compare(db, copy);
  sqlite3 *s = open_db(db);
  int previous = scalar(s, "SELECT revision FROM state");
  close_db(s);
  run(NULL, db, "rename", "far", "distant", NULL);
  save();
  expect("SELECT revision FROM state", previous + 1);
  char stale[64];
  snprintf(stale, sizeof stale, "stale=%d", previous);
  run(stale, db, "add", "test/s3/change.lang", NULL, "DB_CONFLICT");
  contains(fault, "stale snapshot revision");
  compare(db, copy);
  run(NULL, db, "rename", "distant", "far", NULL);
  save();
  s = open_db(db);
  exec_sql(s, "BEGIN IMMEDIATE");
  add("test/s3/change.lang", "DB_BUSY");
  exec_sql(s, "ROLLBACK");
  close_db(s);
  compare(db, copy);
  s = open_db(db);
  exec_sql(s, "BEGIN");
  require(scalar(s, "SELECT count(*) FROM def") == 5, "read snapshot");
  add("test/s3/change.lang", "DB_BUSY");
  require(scalar(s, "SELECT count(*) FROM def") == 5, "isolated reader");
  exec_sql(s, "COMMIT");
  close_db(s);
  compare(db, copy);
  run("reader", db, "add", "test/s3/change.lang", NULL, NULL);
  contains(result, "\"rehashed\":4");
  expect("SELECT count(*) FROM def", 10);
  s = open_db(db);
  exec_sql(s, "PRAGMA user_version=99");
  close_db(s);
  add("test/s3/graph.lang", "DB_VERSION");
  contains(fault, "unknown application or schema version");
  run(NULL, db, "type", "seed", NULL, "DB_VERSION");
  expect("PRAGMA user_version", 99);
  s = open_db(db);
  exec_sql(s, "PRAGMA user_version=1; PRAGMA application_id=1");
  close_db(s);
  add("test/s3/graph.lang", "DB_VERSION");
  contains(fault, "unknown application or schema version");
  run(NULL, db, "type", "seed", NULL, "DB_VERSION");
  contains(fault, "unknown application or schema version");
  s = open_db(db);
  exec_sql(s, "PRAGMA user_version=0; PRAGMA application_id=0");
  close_db(s);
  add("test/s3/graph.lang", "DB_VERSION");
  contains(fault, "unversioned database is not empty");
  expect("PRAGMA application_id", 0);
  expect("PRAGMA user_version", 0);
  expect("SELECT count(*) FROM def", 10);
  /* Foreign unversioned SQLite file with unrelated tables must fail closed. */
  if (unlink(other)) require(errno == ENOENT, "clear foreign fixture");
  s = NULL;
  require(sqlite3_open_v2(other, &s, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK,
          "create foreign fixture");
  exec_sql(s, "CREATE TABLE foreign_tbl(x INTEGER)");
  close_db(s);
  run(NULL, other, "add", "test/s3/graph.lang", NULL, "DB_VERSION");
  contains(fault, "unversioned database is not empty");
  s = open_db(other);
  require(scalar(s, "SELECT count(*) FROM sqlite_schema") == 1, "foreign schema untouched");
  require(scalar(s, "PRAGMA application_id") == 0, "foreign app_id untouched");
  require(scalar(s, "PRAGMA user_version") == 0, "foreign version untouched");
  close_db(s);
  require(!unlink(other), "remove foreign fixture");
  fresh();
  /* Arena OOM inside get_blob during conversion replay must fail with DB_LIMIT. */
  add("test/s3/conversion.lang", NULL);
  save();
  write_file(src, "def bound : Nat := natSub 5 1\n");
  run("conv_oom", db, "add", src, NULL, "DB_LIMIT");
  require(!unlink(src), "remove conv_oom source");
  compare(db, copy);
  fresh();
  add("test/s3/graph.lang", NULL);
  s = open_db(db);
  exec_sql(s, "UPDATE def SET core=zeroblob(length(core)) WHERE key=(SELECT key FROM name WHERE name='via')");
  close_db(s);
  run(NULL, db, "type", "via", NULL, "DB_CORRUPT");
  add("test/s3/change.lang", "DB_CORRUPT");
  run(NULL, db, "export", other, NULL, "DB_CORRUPT");
  require(lstat(other, &info) == -1 && errno == ENOENT, "bad export not published");
  fresh();
  write_file(db, "not a sqlite file, it must be preserved");
  add("test/s3/graph.lang", "DB_CORRUPT");
  read_file(db, result, sizeof result);
  require(!strcmp(result, "not a sqlite file, it must be preserved"), "damaged file overwritten");
  fresh();
}

/* A new database per source, including the generated cell and cocell
   declarations, computational paths, dependent indices and large bounds. */
static void round_trip(const char *file) {
  current = file;
  add(file, NULL);
  save();
  run(NULL, other, "import", copy, NULL, NULL);
  compare(db, other);
  require(!unlink(other), "remove imported graph");
  sqlite3 *s = open_db(db);
  int count = scalar(s, "SELECT count(*) FROM name");
  close_db(s);
  add(file, NULL);
  char want[64];
  snprintf(want, sizeof want, "\"reused\":%d", count);
  contains(result, "\"rehashed\":0");
  contains(result, want);
  /* Compare all seven content/graph tables and the graph digest after re-add. */
  const char *tables[] = {"def", "name", "member", "dep", "link", "law", "obligation"};
  s = open_db(db);
  char *attach = sqlite3_mprintf("ATTACH %Q AS rhs", copy);
  require(attach != NULL, "attach re-add copy");
  exec_sql(s, attach);
  sqlite3_free(attach);
  for (size_t i = 0; i < sizeof tables / sizeof *tables; ++i) {
    char sql[512];
    const char *t = tables[i];
    snprintf(sql, sizeof sql,
      "SELECT EXISTS(SELECT * FROM main.%s EXCEPT SELECT * FROM rhs.%s)"
      " OR EXISTS(SELECT * FROM rhs.%s EXCEPT SELECT * FROM main.%s)", t, t, t, t);
    require(!scalar(s, sql), t);
  }
  require(scalar(s, "SELECT revision FROM main.state") == 2, "re-add revision");
  require(scalar(s, "SELECT main.state.digest=rhs.state.digest FROM main.state,rhs.state") == 1,
          "re-add graph digest");
  close_db(s);
  fresh();
  current = "storage";
  ++modules;
}

static void rejected(const char *file, const char *code) {
  current = file;
  add(file, code);
  struct stat st;
  if (lstat(db, &st) == 0) expect("SELECT count(*) FROM sqlite_schema", 0);
  else require(errno == ENOENT, "failed initial admission left a database");
  fresh();
  current = "storage";
}

static void programs(void) {
  DIR *dirp = opendir("examples");
  struct dirent *e;
  char path[512], line[256], name[128], verdict[80], rest;
  require(dirp != NULL, "examples");
  while ((e = readdir(dirp)) != NULL) {
    size_t len = strlen(e->d_name);
    if (len < 6 || strcmp(e->d_name + len - 5, ".lang")) continue;
    int n = snprintf(path, sizeof path, "examples/%s", e->d_name);
    require(n > 0 && (size_t)n < sizeof path, "example path");
    round_trip(path);
  }
  require(!closedir(dirp), "close examples");
  const char *suites[] = {"parse", "check", "s2"};
  int before = refusals;
  for (size_t i = 0; i < sizeof suites / sizeof *suites; ++i) {
    snprintf(path, sizeof path, "test/%s/expect.txt", suites[i]);
    FILE *f = fopen(path, "rb");
    require(f != NULL, path);
    while (fgets(line, sizeof line, f)) {
      require(sscanf(line, "%127s %79s %c", name, verdict, &rest) == 2, "S2 row");
      snprintf(path, sizeof path, "test/%s/%s", suites[i], name);
      if (!strcmp(path, "test/parse/deep.lang")) {
        /* The generated S2 depth control from test/gate.c. */
        FILE *tmp = fopen(src, "wb");
        require(tmp != NULL, "open depth control");
        fputs("def deep : Nat := ", tmp);
        for (int j = 0; j < 1100; ++j) fputc('(', tmp);
        fputc('1', tmp);
        for (int j = 0; j < 1100; ++j) fputc(')', tmp);
        fputc('\n', tmp);
        require(!ferror(tmp) && !fclose(tmp), "write depth control");
        rejected(src, verdict);
        require(!unlink(src), "remove depth control");
      } else if (!strcmp(verdict, "ok")) round_trip(path);
      else rejected(path, verdict);
    }
    require(feof(f) && !ferror(f) && !fclose(f), "close S2 manifest");
  }
  rejected("test/ir/tree.lang", "REFUSE_RUNTIME_TREE");
  rejected("test/ir/closure.lang", "REFUSE_RUNTIME_CLOSURE");
  require(refusals - before >= 101, "all reviewed S2 refusals");
  round_trip("test/ir/lazy.lang");
  round_trip("test/ir/spine.lang");
  round_trip("test/ir/proof-trap.lang");
  require(modules >= 68, "all reviewed S2 modules");
  printf("S3 rejected initial admissions: %d S2 fixtures\n", refusals - before);
  printf("S3 round trips: %u modules\n", modules);
}

static void damage(void) {
  const char *mutations[] = {
    "DELETE FROM law",
    "DELETE FROM obligation WHERE kind='conversion'",
    "UPDATE obligation SET evidence=x'00' WHERE kind='budget'",
    "DELETE FROM dep WHERE kind='explicit'",
    "DELETE FROM link",
    "UPDATE name SET name='wrong' WHERE name='seed'",
    "UPDATE def SET type=x'00' WHERE key NOT IN (SELECT key FROM name)",
    "CREATE TABLE unexpected(x TEXT)",
    "UPDATE state SET revision=revision+1"
  };
  add("test/s3/graph.lang", NULL);
  add("test/s3/change.lang", NULL);
  save();
  for (size_t i = 0; i < sizeof mutations / sizeof *mutations; ++i) {
    current = mutations[i];
    fresh();
    run(NULL, db, "import", copy, NULL, NULL);
    sqlite3 *s = open_db(db);
    exec_sql(s, mutations[i]);
    close_db(s);
    run(NULL, db, "type", "via", NULL, "DB_CORRUPT");
    run(NULL, other, "import", db, NULL, "DB_CORRUPT");
    struct stat info;
    require(lstat(other, &info) == -1 && errno == ENOENT, "no corrupted import");
    add("test/s3/graph.lang", "DB_CORRUPT");
  }
  current = "storage";
  fresh();
}

/* Rename uses only the schema, revision and relevant rows. */
static void damaged_rename(void) {
  const char *mutations[] = {
    "UPDATE state SET revision=revision+1",
    "CREATE TABLE unexpected(x TEXT)",
    "UPDATE name SET key=(SELECT key FROM name WHERE name='far') WHERE name='seed'",
    "UPDATE name SET labels=x'80' WHERE name='seed'",
    "UPDATE def SET core=x'00' WHERE key=(SELECT key FROM name WHERE name='seed')"
  };
  add("test/s3/graph.lang", NULL);
  save();
  for (size_t i = 0; i < sizeof mutations / sizeof *mutations; ++i) {
    current = mutations[i];
    fresh();
    run(NULL, db, "import", copy, NULL, NULL);
    sqlite3 *s = open_db(db);
    exec_sql(s, mutations[i]);
    int revision = scalar(s, "SELECT revision FROM state");
    close_db(s);
    run(NULL, db, "rename", "seed", "changed", "DB_CORRUPT");
    expect("SELECT count(*) FROM name WHERE name='seed'", 1);
    expect("SELECT revision FROM state", revision);
  }
  current = "storage";
  fresh();
}

static void run_craft(const char *variant, const char *path) {
  char mode[64];
  int status;
  pid_t pid, done;
  snprintf(mode, sizeof mode, "craft=%s", variant);
  pid = fork();
  require(pid >= 0, "fork craft");
  if (pid == 0) {
    if (!freopen("/dev/null", "rb", stdin) || !freopen(out, "wb", stdout) ||
        !freopen(err, "wb", stderr)) _exit(126);
    execl("build/dbfail", "dbfail", mode, path, (char *)NULL);
    _exit(127);
  }
  do { done = waitpid(pid, &status, 0); } while (done < 0 && errno == EINTR);
  require(done == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0, variant);
}

/* Pre-merge review regressions covering soundness, replay, decoding, queries and CLI. */
static void review_regressions(void) {
  /* Cold observer dependency tracking: type soundness and overflow fits. */
  current = "observe-reads";
  batch("def tag : Sum Unit Unit := inl unit\n"
        "def opt_s : Option (Sum Unit Unit) := none\n"
        "def P : Sum Unit Unit -> Type 0 := fun (s : Sum Unit Unit) => "
        "either (fun (u : Unit) => Nat) (fun (u : Unit) => Flag) s\n"
        "def mk : (s : Sum Unit Unit) -> P s := fun (s : Sum Unit Unit) => "
        "elim (fun (x : Sum Unit Unit) => P x) (fun (u : Unit) => 42) (fun (u : Unit) => flagYes) s\n"
        "def derived := fun (u : Unit) => mk (option tag (fun (s : Sum Unit Unit) => s) opt_s)\n",
        NULL);
  save();
  batch("def tag : Sum Unit Unit := inr unit\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"derived\"");
  compare(db, copy);
  fresh();

  batch("def n : Nat := 1\ndef opt_n : Option Nat := none\n", NULL);
  batch("def bad : Unit -> Nat := fun (u : Unit) => "
        "natAdd (option n (fun (k : Nat) => k) opt_n) 1 fits\n", NULL);
  save();
  batch("def n : Nat := 18446744073709551615\n", "REFUSE_TRAP");
  contains(fault, "\"name\":\"bad\"");
  compare(db, copy);
  fresh();

  batch("def n : Nat := 1\n"
        "def opt_n : Option (Prod Nat Unit) := none\n"
        "def bad : Unit -> Nat := fun (u : Unit) => "
        "natAdd (option n (fun (p : Prod Nat Unit) => first p) opt_n) 1 fits\n", NULL);
  save();
  batch("def n : Nat := 18446744073709551615\n", "REFUSE_TRAP");
  contains(fault, "\"name\":\"bad\"");
  compare(db, copy);
  fresh();

  /* Nested refl in a lambda binder annotation must keep conversion guards. */
  current = "binder-refl";
  batch("def a : Nat := 1\ndef b : Nat := 1\n"
        "def K : (u : Nat) -> (v : Nat) -> Path Nat u v -> Type 0 := "
        "fun (u : Nat) (v : Nat) (q : Path Nat u v) => Nat\n"
        "def law : (x : Nat) -> Path Nat 0 0 := fun (x : K a b refl) => refl\n", NULL);
  save();
  batch("def b : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"law\"");
  compare(db, copy);
  fresh();

  /* Warm vs cold cache invariance for lazy PathEnds and Deferred thunks. */
  current = "cache-invariance";
  batch("def a : Nat := 1\ndef T : Type 0 := Path Nat a 1\n"
        "def use1 : Nat := (fun (p : T) => 0) refl\n", NULL);
  batch("def use2 : Prod T Nat := pair refl a\n", NULL);
  rebuilt("def a : Nat := 1\ndef T : Type 0 := Path Nat a 1\n"
          "def use1 : Nat := (fun (p : T) => 0) refl\n"
          "def use2 : Prod T Nat := pair refl a\n");
  fresh();

  batch("def a : Nat := 1\n"
        "def f : Nat -> (Prod Nat Nat -> Nat) := fun (x : Nat) (p : Prod Nat Nat) => x\n"
        "def g : Prod Nat Nat -> Nat := f a\n"
        "def use1 : Nat := g (pair 0 0)\n", NULL);
  batch("def use2 : Prod (Path Nat (g (pair 0 0)) 1) Nat := pair refl a\n", NULL);
  rebuilt("def a : Nat := 1\n"
          "def f : Nat -> (Prod Nat Nat -> Nat) := fun (x : Nat) (p : Prod Nat Nat) => x\n"
          "def g : Prod Nat Nat -> Nat := f a\n"
          "def use1 : Nat := g (pair 0 0)\n"
          "def use2 : Prod (Path Nat (g (pair 0 0)) 1) Nat := pair refl a\n");
  fresh();

  /* DefInfo.type must not leak unforced Deferred thunks across declarations. */
  batch("def a : Nat := 1\ndef b : Nat := 2\n"
        "def mk : (p : Prod Nat Nat) -> (u : Unit) -> Path Nat (first p) (first p) := "
        "fun (p : Prod Nat Nat) (u : Unit) => refl\n"
        "def x := mk (pair a b)\n", NULL);
  batch("def y : Path Nat (x unit @ i0) 1 := refl\n", NULL);
  rebuilt("def a : Nat := 1\ndef b : Nat := 2\n"
          "def mk : (p : Prod Nat Nat) -> (u : Unit) -> Path Nat (first p) (first p) := "
          "fun (p : Prod Nat Nat) (u : Unit) => refl\n"
          "def x := mk (pair a b)\n"
          "def y : Path Nat (x unit @ i0) 1 := refl\n");
  fresh();

  /* Erased cell, constructor and projection references must stay in the graph. */
  current = "erased-family";
  batch("cell A := mkA (valA : Nat)\n"
        "def x : Type 0 := Path (Fin (valA (mkA 5))) 0 0\n"
        "cell B := mkB (k : Fin (valA (mkA 5)))\n"
        "def p : Path ((fun (X : Type 0) => Nat) A) 0 0 := refl\n", NULL);
  query("refs", "x");
  contains(result, "\"A\"");
  query("refs", "B");
  contains(result, "\"A\"");
  query("refs", "p");
  contains(result, "\"A\"");
  query("callers", "A");
  contains(result, "\"B\"");
  contains(result, "\"p\"");
  contains(result, "\"x\"");
  query("dependents", "A");
  contains(result, "\"B\"");
  contains(result, "\"p\"");
  contains(result, "\"x\"");
  save();
  batch("cell A := mkA (valA : Flag)\n", "DB_REPAIR");
  compare(db, copy);
  batch("cell A := mkA (valA : x)\n", "DB_CYCLE");
  compare(db, copy);
  fresh();

  /* finAll fallback must not leak USE_ENDPOINT into conversion-guarded laws. */
  current = "fin-all";
  batch("def target : Nat := 1\n"
        "def probe : Fin 2 -> Nat := fun (x : Fin 2) => flagIf (natEq (finValue 2 x) 0) target 1\n"
        "def law : (x : Fin 2) -> Path Nat (probe x) 1 := fun (x : Fin 2) => refl\n", NULL);
  batch("def target : Nat := natAdd 1 0 fits\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":2");
  save();
  batch("def target : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"law\"");
  compare(db, copy);
  fresh();

  batch("def target : Nat := 1\n"
        "def probe : Fin 2 -> Nat := fun (x : Fin 2) => flagIf (natEq (finValue 2 x) 0) target 1\n"
        "def law : (x : Fin 2) -> Path Nat 1 1 := fun (x : Fin 2) => fun (i : I) => probe x\n", NULL);
  batch("def target : Nat := natAdd 1 0 fits\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":2");
  save();
  batch("def target : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"law\"");
  compare(db, copy);
  fresh();

  /* Speculative ordinary check in check_lam must not memoize Deferred or PathEnds. */
  batch("def a : Nat := 1\n"
        "def probe : Fin 2 -> Nat := fun (x : Fin 2) => flagIf (natEq (finValue 2 x) 0) 1 1\n"
        "def K : Nat -> Type 0 := fun (n : Nat) => (x : Fin 2) -> Path Nat n (probe x)\n"
        "def law : K a := fun (x : Fin 2) => refl\n", NULL);
  save();
  batch("def a : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"law\"");
  compare(db, copy);
  fresh();

  batch("def a : Nat := 1\n"
        "def probe : Fin 2 -> Nat := fun (x : Fin 2) => flagIf (natEq (finValue 2 x) 0) 0 0\n"
        "def boom : (p : Path Nat a 1) -> (x : Fin 2) -> Prod (Path Nat (p @ i0) 1) Nat := "
        "fun (p : Path Nat a 1) (x : Fin 2) => pair refl ((fun (q : Path Nat 0 (probe x)) => 0) refl)\n",
        NULL);
  save();
  batch("def a : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"boom\"");
  compare(db, copy);
  fresh();

  /* Inferred declarations must reject Type 2 anywhere in compound types. */
  current = "inferred-univ";
  const char *high_univs[] = {
    "def f := fun (n : Nat) => Type 1\n",
    "def q := pair (Type 1) 0\n",
    "def s := some (Type 1)\n",
    "def l := [Type 1]\n",
    "def p := fun (i : I) => Type 1\n"
  };
  for (size_t i = 0; i < sizeof high_univs / sizeof *high_univs; ++i) {
    batch(high_univs[i], "TYPE_UNIVERSE");
    fresh();
  }

  /* Equal-key nominal family switch through a HIT boundary must be refused. */
  current = "hit-nominal";
  batch("cell Coin := heads | tails\n"
        "cell Shade := light | dark\n"
        "def c1 : Type 0 := Coin\n"
        "def c2 : Type 0 := c1\n"
        "cell Box := box (T : Type 0) | seg (i : I) [ ~i -> box c2, i -> box Coin ]\n"
        "def unpack : Box -> Type 0 := fun x => fold (fun (T : Type 0) => T) (fun (i : I) => Coin) x\n",
        NULL);
  save();
  batch("def c1 : Type 0 := Shade\n", "DB_REPAIR");
  contains(fault, "\"name\":\"unpack\"");
  compare(db, copy);
  fresh();

  /* Inferred def over a Glue PathP must record conversion guards before encoding. */
  current = "glue-inferred";
  batch("def flip : Flag := flagYes\n"
        "def P : Type 0 := Prod Nat Nat\n"
        "def swap : P -> P := fun p => pair (second p) (first p)\n"
        "def swapEquiv : Equiv P P :=\n"
        "  pack swap (fun y =>\n"
        "    pack (pack (swap y) refl) (fun z =>\n"
        "      fun (i : I) => pack (swap (payload z @ ~i)) (fun (j : I) => payload z @ (~i \\/ j))))\n"
        "def chooseEq : Flag -> Equiv P P := fun b => flagIf b (idEquiv P) swapEquiv\n"
        "def mk : (b : Flag) ->\n"
        "  PathP (fun (i : I) => Glue P (~i \\/ i) (fun (_ : I) =>\n"
        "    [ ~i -> pack P (chooseEq b), i -> pack P (chooseEq b) ]))\n"
        "    (pair 0 1) (pair 0 1) :=\n"
        "  fun b (i : I) =>\n"
        "    glue (fun (_ : I) => [ ~i -> pair 0 1, i -> pair 0 1 ])\n"
        "      (witness (chooseEq b) (pair 0 1))\n"
        "def inferred := mk flip\n", NULL);
  save();
  batch("def flip : Flag := flagNo\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"inferred\"");
  compare(db, copy);
  fresh();

  /* Replay precheck ordering must report REFUSE_TRAP / DB_CONVERSION, never INTERNAL. */
  current = "replay-order";
  batch("def big : Nat := 1\ndef idx : Fin (natAdd big 1 fits) := 0\n", NULL);
  save();
  batch("def big : Nat := 18446744073709551615\n", "REFUSE_TRAP");
  contains(fault, "\"name\":\"idx\"");
  compare(db, copy);
  fresh();

  batch("def big : Nat := 1\n"
        "def addLaw : Path Nat (natAdd big 1 fits) (natAdd big 1 fits) := refl\n", NULL);
  save();
  batch("def big : Nat := 18446744073709551615\n", "REFUSE_TRAP");
  contains(fault, "\"name\":\"addLaw\"");
  compare(db, copy);
  fresh();

  batch("def bound : Nat := 4\ndef slot : Fin 4 := 1\n"
        "def idx : Fin (finValue bound (finAdd bound slot slot)) := 0\n", NULL);
  save();
  batch("def bound : Nat := 0\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"idx\"");
  compare(db, copy);
  fresh();

  batch("def big : Nat := 1\n"
        "def f : (x : Fin (natSub big big)) -> Path Nat (natAdd big 1 fits) (natAdd big 1 fits) := fun _ => refl\n",
        NULL);
  save();
  batch("def big : Nat := 18446744073709551615\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"f\"");
  compare(db, copy);
  fresh();

  /* DB_CYCLE on members of pending cell and cocell dependents. */
  current = "member-cycle";
  batch("def root : Nat := 1\ncell Box := mkBox (val : Fin root)\n", NULL);
  save();
  batch("def root : Nat := finValue 1 (val (mkBox 0))\n", "DB_CYCLE");
  compare(db, copy);
  fresh();

  batch("def root : Nat := 1\n"
        "cocell Stream (A : Type 0) := mkStream (obs : A) (step : Fin root -> Stream A)\n", NULL);
  save();
  batch("def root : Nat := obs Nat (mkStream Nat Nat (fun (n : Nat) => n) "
        "(fun (n : Nat) (k : Fin 1) => n) 0)\n", "DB_CYCLE");
  compare(db, copy);
  fresh();

  /* langc type on definitions mentioning a cocell, before and after rename. */
  current = "cocell-type";
  add("test/s2/cocell-cofield-names.lang", NULL);
  query("type", "a0");
  contains(result, "\"type\":\"Walker Nat\"");
  run(NULL, db, "rename", "Walker", "Worker", NULL);
  query("type", "a0");
  contains(result, "\"type\":\"Worker Nat\"");
  fresh();

  add("examples/cells.lang", NULL);
  query("type", "countdown");
  contains(result, "\"type\":\"Nat -> Counter Nat\"");
  fresh();

  /* Cell/cocell updates, nominal-field repair and cell-signature conversion rejection. */
  current = "cell-updates";
  batch("cell Coin := heads | tails\ncell Shade := light | dark\n"
        "cell Box := mk (x : Coin)\ndef b : Box := mk heads\n"
        "def projBox : Box -> Coin := fun v => x v\n", NULL);
  save();
  batch("cell Box := mk (x : Shade)\n", "DB_REPAIR");
  compare(db, copy);
  batch("cell Box := mk (x : Coin) | alt\n", "DB_REPAIR");
  compare(db, copy);
  batch("cell Box := mk (x : Shade)\ndef b : Box := mk light\n"
        "def projBox : Box -> Shade := fun v => x v\n", NULL);
  query("type", "projBox");
  contains(result, "Box -> Shade");
  fresh();

  batch("def width : Nat := 3\ncell Box := mk (i : Fin width)\n"
        "def Label : Type 0 := Flag\n"
        "cocell Meter (A : Type 0) := start (obs : A) (step : Label -> Meter A)\n", NULL);
  save();
  batch("def width : Nat := natAdd 1 2 fits\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"Box\"");
  contains(fault, "cell signature");
  compare(db, copy);
  batch("def Label : Type 0 := (fun (X : Type 0) => X) Flag\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"Meter\"");
  contains(fault, "cell signature");
  compare(db, copy);
  batch("def width : Nat := 2\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"Box\"");
  compare(db, copy);
  batch("def Label : Type 0 := Nat\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"Meter\"");
  compare(db, copy);
  fresh();

  batch("def width : Nat := 1\n"
        "cell Loop := pt (n : Nat) | seg (i : I) [ ~i -> pt (natAdd width 1 fits), i -> pt 2 ]\n",
        NULL);
  save();
  batch("def width : Nat := 18446744073709551615\n", "DB_CONVERSION");
  contains(fault, "\"name\":\"Loop\"");
  compare(db, copy);
  fresh();

  /* Streaming hash_def handles valid combined >16 MiB (core, type) frames. */
  current = "large-frame";
  batch("cell C := mk\ndef v0 := mk\n"
        "def v1 := pair v0 v0\ndef v2 := pair v1 v1\ndef v3 := pair v2 v2\ndef v4 := pair v3 v3\n"
        "def v5 := pair v4 v4\ndef v6 := pair v5 v5\ndef v7 := pair v6 v6\ndef v8 := pair v7 v7\n"
        "def v9 := pair v8 v8\ndef v10 := pair v9 v9\ndef v11 := pair v10 v10\ndef v12 := pair v11 v11\n"
        "def v13 := pair v12 v12\ndef v14 := pair v13 v13\ndef v15 := pair v14 v14\ndef v16 := pair v15 v15\n"
        "def big := pair v16 (pair v16 v16)\n", NULL);
  expect("SELECT length(core)+length(type) > 16777216 FROM name JOIN def USING(key) WHERE name='big'", 1);
  query("refs", "big");
  contains(result, "\"v16\"");
  fresh();

  /* Crafted valid-checksum databases with malformed FieldInfo/CtorInfo/FamilyInfo shapes. */
  current = "crafted-decode";
  const char *variants[] = {
    "ends", "fun_arity", "fun_zero", "flag_gt1", "pt_boundary",
    "bad_boundary", "ctor_underflow", "outside_block", "sort_oob", "ctor_owner"
  };
  for (size_t i = 0; i < sizeof variants / sizeof *variants; ++i) {
    if (unlink(other)) require(errno == ENOENT, "clear crafted db");
    run_craft(variants[i], other);
    run(NULL, other, "type", "Bad", NULL, "DB_CORRUPT");
    require(!unlink(other), "remove crafted db");
  }

  /* Non-ASCII UTF-8 must pass through db_json without Latin-1 mojibake. */
  current = "utf8-json";
  query("why", "caf\xc3\xa9");
  contains(result, "\"code\":\"caf\xc3\xa9\"");
  absent(result, "\\u00c3");
  char utf8_path[256];
  file_path(utf8_path, "caf\xc3\xa9.lang");
  add(utf8_path, "IO");
  contains(fault, "caf\xc3\xa9.lang");
  absent(fault, "\\u00c3");

  /* All reachable refusal and verifier codes must have specific help entries. */
  current = "help-codes";
  const char *codes[] = {
    "HIT_INDEX", "DOMAIN_FAMILY", "BLOCK_ORDER", "GLUE_BINDER", "UNGLUE_TYPE",
    "CHECK_DEPTH", "CHECK_LIMIT", "REFUSE_RESIDUAL", "REFUSE_OVERFLOW",
    "REFUSE_DIVISOR", "REFUSE_EVIDENCE", "REFUSE_BOUNDS", "REFUSE_FLAG",
    "REFUSE_LOCAL", "REFUSE_PAYLOAD", "REFUSE_DEMAND", "REFUSE_IR", "OOM", "INTERNAL"
  };
  for (size_t i = 0; i < sizeof codes / sizeof *codes; ++i) {
    query("why", codes[i]);
    absent(result, "Correct the reported constraint");
  }
  batch("cell Vec : Nat -> Type 0 := mk\n", "HIT_INDEX");
  fresh();
  batch("cell Bad := mk [ i0 -> mk ]\n", "DOMAIN_FAMILY");
  fresh();
  batch("cell Loop (x : Loop) := mk\n", "BLOCK_ORDER");
  fresh();
  batch("def u : Nat := unglue 0\n", "UNGLUE_TYPE");
  fresh();
  batch("def g : Path (Type 0) Nat Nat := fun (i : I) => Glue Nat (~i \\/ i) "
        "(fun (j : I) => [ ~i -> pack Nat (idEquiv Nat), i -> pack Nat (idEquiv Nat) ])\n",
        "GLUE_BINDER");
  fresh();
  batch("def f : Nat -> Nat -> Nat := fun n m => option 0 (fun w => natAdd (natSub n 1) m w) "
        "(addFits (natSub n 1) m)\n", "REFUSE_OVERFLOW");
  fresh();
  current = "storage";
}

static void data_programs(unsigned slice, unsigned positive, unsigned negative) {
  char file[256], name[128], code[80];
  unsigned old_modules = modules;
  int before = refusals, got;
  snprintf(file, sizeof file, "test/s%u/expect.txt", slice);
  FILE *f = fopen(file, "rb");
  require(f != NULL, "data and task manifest");
  while ((got = fscanf(f, "%127s %79s", name, code)) == 2) {
    snprintf(file, sizeof file, "test/s%u/%s", slice, name);
    if (!strcmp(code, "ok")) round_trip(file);
    else rejected(file, code);
  }
  require(got == EOF && !ferror(f) && feof(f) && !fclose(f), "read manifest");
  require(modules - old_modules >= positive && (unsigned)(refusals - before) >= negative, "coverage");
  printf("S%u initial admissions refused: %d, round trips: %u\n", slice, refusals - before, modules - old_modules);
  require(!fflush(stdout), "flush counts before fork");
}

/* The source budgets below fit S5. The executable must also fit the
   supervisor, the fixed memory image and the proved demand fragment. */
static void workflow_replay(void) {
  fresh();
  current = "S6 Entry resources on a changed dependency";
  const char *stem =
    "def d := limits (millis t) (bytes 16) (bytes 65536) n (millis 1)\n"
    "def x := ask (Pi \"offline\" ReadOnly) (prompt \"A\") d\n"
    "def u : Task (Result Reply Fault) := then x done\n"
    "def law : Path (Task (Result Reply Fault)) u x := thenRight (Result Reply Fault) x\n"
    "def main := entry (inputLimits 0 (bytes 0)) "
    "(fun _ => then u (fun _ => done (exit \"ok\" Success)))\n";
  char buf[1024];
  snprintf(buf, sizeof buf, "def n := 1\ndef t := 10\n%s", stem);
  batch(buf, NULL);
  batch("def n := 2\ndef t := 100\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":1");
  snprintf(buf, sizeof buf, "def n := 2\ndef t := 100\n%s", stem);
  rebuilt(buf);
  save();
  batch("def n := 4096\n", "WASM_RESERVE");
  contains(fault, "\"main\"");
  compare(db, copy);
  batch("def t := 2147483647\n", "WASM_DEADLINE");
  contains(fault, "\"main\"");
  compare(db, copy);
  batch("def u := first x x\n", "PATH_END");
  compare(db, copy);
  fresh();
  current = "S6 demand after changing a pure dependency";
  batch("def selectText : Text -> Exit := fun s => exit s Success\n"
        "def main := entry (inputLimits 1 (bytes 32)) "
        "(fun xs => done (selectText (fold (fun s _ => s) \"\" xs)))\n", NULL);
  save();
  batch("def selectText : Text -> Exit := fun s => fold (fun _ => exit \"ok\" Success) "
        "(fun _ => exit \"bad\" HandledFailure) (decode Reason s)\n", "REFUSE_RESIDUAL");
  contains(fault, "\"main\"");
  compare(db, copy);
  fresh();
  const char *codes[] = {"WASM_RESERVE", "WASM_DEADLINE", "WASM_ENTRY", "WASM_SCAN"};
  for (size_t i = 0; i < sizeof codes / sizeof *codes; ++i) {
    query("why", codes[i]);
    absent(result, "Correct the reported constraint");
    absent(result, "\"hint\":\"\"");
  }
}

static void task_replay(void) {
  current = "Task wire format";
  batch("def ready := done 1\n", NULL);
  /* Independently framed Task Nat, done Nat 1 and a 62-byte digest input. */
  expect("SELECT count(*) FROM name JOIN def USING(key) WHERE name='ready'"
         " AND hex(core)='0101010000000A450000010A000000000A460000020A0000000004000000000000000100'"
         " AND hex(type)='01010A450000010A00000000'"
         " AND hex(key)='D7200CD850B5ED00B681ADDAFC6E4F1B7B16F7DF41440CF9"
                        "E59CB91D6FC179F56A09172A0431333686DBA55E4C219A80'", 1);
  fresh();
  const char *shapes[] = {
    "task_valid", "task_arity", "task_instance", "task_field", "task_watch", "task_cell",
    "self_ref_unit", "self_ref_task", "cocell_fwd_ref",
    "budget_bad_ver", "budget_overlong", "budget_bad_writes", "budget_bad_scalar"
  };
  for (size_t i = 0; i < sizeof shapes / sizeof *shapes; ++i) {
    current = shapes[i];
    run_craft(current, other);
    run(NULL, other, "type", "Bad", NULL, i ? "DB_CORRUPT" : NULL);
    if (!i) contains(result, "d7200cd850b5ed00b681addafc6e4f1b7b16f7df41440cf9");
    require(!unlink(other), "remove Task fixture");
  }
  const char *mismatch_budgets[] = {"budget_missing", "budget_forged"};
  for (size_t i = 0; i < sizeof mismatch_budgets / sizeof *mismatch_budgets; ++i) {
    current = mismatch_budgets[i];
    run_craft(current, other);
    char exp[512];
    snprintf(exp, sizeof exp, "%s/exp.db", dir);
    run(NULL, other, "export", exp, NULL, "DB_CORRUPT");
    unlink(exp);
    fresh();
    run(NULL, db, "import", other, NULL, "DB_CORRUPT");
    write_file(src, "def Bad : Task Nat := done 1\n");
    run(NULL, other, "add", src, NULL, "DB_CORRUPT");
    require(!unlink(src) && !unlink(other), "remove budget mismatch fixture");
  }
  fresh();
  current = "same-batch duplicate-key Task add";
  batch("def t1 : Task Nat := done 1\ndef t2 : Task Nat := done 1\n", NULL);
  contains(result, "\"reused\":1");
  fresh();
  current = "unprintable OP_TASK_CELL in 2-path type";
  batch("def a := done Denied\ndef b := done Over\n"
        "def p : Path (Task Fault) (first a b) (first b a) := firstSwap Fault a b\n"
        "def q : Path (Path (Task Fault) (first a b) (first b a)) p p := refl\n", NULL);
  run(NULL, db, "type", "q", NULL, "DB_ENCODING");
  fresh();
  current = "Task and Entry budget dependencies";
  const char *program =
    "def cap := limits (millis ms) (bytes 3) (bytes 1) 1 (millis 1)\n"
    "def a := ask (Codex \"x\" ReadOnly) (prompt \"hi\") cap\n"
    "def b := first a a\n"
    "def run := entry (inputLimits argc (bytes 4)) "
    "(fun _ => then b (fun _ => done (exit \"ok\" Success)))\n";
  char buf[2048];
  snprintf(buf, sizeof buf, "def ms := 10\ndef argc := 1\n%s", program);
  batch(buf, NULL);
  query("type", "a");
  contains(result, "Task (Result Reply Fault)");
  query("find", "Task (Result Reply Fault)");
  contains(result, "\"a\"");
  contains(result, "\"b\"");
  query("refs", "run");
  contains(result, "\"argc\"");
  contains(result, "\"b\"");
  query("dependents", "ms");
  contains(result, "\"run\"");
  expect("SELECT count(*) FROM obligation WHERE kind='budget' AND substr(evidence,1,1)=x'54'", 3);
  /* T, version, P, W in LEB128, notice slots and bytes, reply bytes,
     input count and bytes, write bit. W for a goes from 20016 to 20018. */
  expect("SELECT count(*) FROM obligation WHERE kind='budget' AND evidence=x'540101B09C01010103000000'", 1);
  batch("def ms := 12\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":4");
  expect("SELECT count(*) FROM obligation WHERE kind='budget' AND evidence=x'540101B29C01010103000000'", 1);
  batch("def argc := 2\n", NULL);
  contains(result, "\"dependent_checks\":0");
  expect("SELECT count(*) FROM obligation WHERE kind='budget' AND evidence=x'540102CC9C01020206020400'", 1);
  snprintf(buf, sizeof buf, "def ms := 12\ndef argc := 2\n%s", program);
  rebuilt(buf);
  save();
  batch("def ms := 2147483647\n", "TASK_BOUND");
  contains(fault, "\"b\"");
  compare(db, copy);
  batch("def argc := 65\n", "INPUT_LIMIT");
  contains(fault, "\"run\"");
  compare(db, copy);
  fresh();
  current = "concurrency replay under continuation";
  batch("def grant := ReadOnly\n"
        "def cap := limits (millis 1) (bytes 1) (bytes 1) 0 (millis 0)\n"
        "def a := ask (Pi \"x\" ReadOnly) (prompt \"a\") cap\n"
        "def f : Result Reply Fault -> Task (Result Reply Fault) := "
        "fun r => fold (fun _ => a) (fun _ => ask (Pi \"x\" grant) (prompt \"b\") cap) r\n"
        "def result := first a (then a f)\n", NULL);
  query("refs", "f");
  contains(result, "\"grant\"");
  contains(result, "\"a\"");
  save();
  batch("def grant := WorkspaceWrite\n", "TASK_INTERFERENCE");
  contains(fault, "\"result\"");
  compare(db, copy);
  fresh();
  current = "path transport and endpoint replay";
  batch("def a := done Denied\ndef b := done Over\n"
        "def picked := first b a\n"
        "def law : Path (Task Fault) (first a b) picked := "
        "fun (i : I) => firstSwap Fault a b @ i\n"
        "def direct : Path (Task Fault) (first a b) (first b a) := firstSwap Fault a b\n", NULL);
  query("refs", "law");
  contains(result, "\"picked\"");
  contains(result, "\"b\"");
  batch("def b := done Limited\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":2");
  save();
  batch("def picked := first a b\n", "PATH_END");
  contains(fault, "\"law\"");
  compare(db, copy);
  fresh();
  current = "erased input premise";
  batch("def n := 1\ndef forget : InputLimits -> Nat := fun _ => 2\n"
        "def law : Path (Fin (forget (inputLimits n (bytes 4)))) 1 1 := refl\n", NULL);
  save();
  batch("def n := 65\n", "DB_CONVERSION");
  contains(fault, "\"law\"");
  compare(db, copy);
  fresh();
  current = "closed watch state through an alias";
  batch("def Slot : Type 0 := Unit\n"
        "def cap := limits (millis 3) (bytes 6) (bytes 4) 1 (millis 1)\n"
        "def action : Slot -> Task Unit := fun seed =>\n"
        "  watch (Pi \"m\" ReadOnly) (prompt \"input\") cap seed (fun s _ => s) (fun _ _ => unit)\n", NULL);
  query("refs", "action");
  contains(result, "\"Slot\"");
  save();
  batch("def Slot : Type 0 := Task Unit\n", "DB_CONVERSION");
  contains(fault, "\"action\"");
  compare(db, copy);
  fresh();
  current = "watch callback, match, Task and path replay";
  const char *observe =
    "def cap := limits (millis ms) (bytes 6) (bytes 4) 1 (millis 1)\n"
    "def finish : Unit -> Result Reply Fault -> Flag := fun _ _ => selected\n"
    "def t := watch (Pi \"m\" ReadOnly) (prompt \"input\") cap unit onNotice finish\n"
    "def choose : Flag -> Task Flag := fun f => flagIf f t (done flagNo)\n"
    "def two := then t choose\n"
    "def law : Path (Task Flag) (then two done) two := thenRight Flag two\n";
  snprintf(buf, sizeof buf, "def ms := 3\ndef selected := flagYes\n"
           "def onNotice : Unit -> Event -> Unit := fun s _ => s\n%s", observe);
  batch(buf, NULL);
  query("refs", "t");
  contains(result, "\"onNotice\"");
  contains(result, "\"finish\"");
  batch("def selected := flagNo\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":1");
  contains(result, "\"rehashed\":5");
  batch("def onNotice : Unit -> Event -> Unit := fun _ _ => unit\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"rehashed\":4");
  batch("def ms := 12\n", NULL);
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":1");
  contains(result, "\"budgets\":4");
  snprintf(buf, sizeof buf, "def ms := 12\ndef selected := flagNo\n"
           "def onNotice : Unit -> Event -> Unit := fun _ _ => unit\n%s", observe);
  rebuilt(buf);
  save();
  batch("def ms := 2147483647\n", "TASK_BOUND");
  contains(fault, "\"two\"");
  compare(db, copy);
  fresh();
  const char *codes[] = {"TASK_BOUND", "TASK_SCOPE", "TASK_COHERENCE", "TASK_INTERFERENCE", "INPUT_LIMIT"};
  for (size_t i = 0; i < sizeof codes / sizeof *codes; ++i) {
    query("why", codes[i]);
    absent(result, "Correct the reported constraint");
    absent(result, "\"hint\":\"\"");
  }
  current = "storage";
}

/* Path normalizes the type of its endpoints. An ignored argument can
   disappear along with the only Core node that checked its premise. */
static void erased_data(void) {
  current = "limits erased from a law type";
  batch("def duration := 2\n"
        "def ignore : Limits -> Nat := fun _ => 3\n"
        "def law : Path (Fin (ignore (limits (millis duration) (bytes 1) (bytes 1) 0 (millis 0)))) 0 0 := refl\n", NULL);
  query("refs", "law");
  contains(result, "\"duration\"");
  save();
  batch("def duration := 0\n", "DB_CONVERSION");
  contains(fault, "law");
  compare(db, copy);
  batch("def duration := 0\ndef ignore : Limits -> Nat := fun _ => 3\n"
        "def law : Path (Fin (ignore (limits (millis duration) (bytes 1) (bytes 1) 0 (millis 0)))) 0 0 := refl\n",
        "LIMIT_RANGE");
  compare(db, copy);
  fresh();
  current = "model erased from a law type";
  batch("def modelName := \"local\"\n"
        "def ignore : Agent -> Nat := fun _ => 3\n"
        "def law : Path (Fin (ignore (Pi modelName ReadOnly))) 0 0 := refl\n", NULL);
  save();
  batch("def modelName := \"--flag\"\n", "DB_CONVERSION");
  compare(db, copy);
  batch("def modelName := \"local2\"\n"
        "def law : Path (Fin (ignore (Pi modelName ReadOnly))) 0 0 := refl\n", NULL);
  rebuilt("def modelName := \"local2\"\ndef ignore : Agent -> Nat := fun _ => 3\n"
          "def law : Path (Fin (ignore (Pi modelName ReadOnly))) 0 0 := refl\n");
  fresh();
  current = "append erased under a binder";
  batch("def prefix := \"\"\ndef ignore : Text -> Nat := fun _ => 1\n"
        "def law : (s : Text) -> Path (Fin (ignore (append prefix s))) 0 0 := fun s => refl\n", NULL);
  save();
  batch("def prefix := \"x\"\n", "DB_CONVERSION");
  compare(db, copy);
  fresh();
}

static void data_replay(void) {
  current = "data wire shapes";
  const char *variants[] = {
    "text_valid", "text_utf8", "text_length", "text_short", "text_large",
    "text_arity", "text_inst", "text_field", "agent_arity", "limits_arity",
    "text_proj", "text_agent_proj", "result_arity", "fold_field",
    "elim_arity", "elim_zero", "prog_ctor_arity", "local_fam_arity",
    "local_ann_arity"
  };
  for (size_t i = 0; i < sizeof variants / sizeof *variants; ++i) {
    current = variants[i];
    run_craft(current, other);
    run(NULL, other, "type", "Bad", NULL, i ? "DB_CORRUPT" : NULL);
    if (!i) contains(result, "a67d2e7eb156e5551616c75e457861b4f6be42e93cd1609c");
    require(!unlink(other), "remove data fixture");
  }
  current = "text and decoder evidence";
  batch("def a := \"a\\u0000b\"\ndef b := \"a\\u0000c\"\n"
        "def alias := \"\\u0061\\u0000b\"\n", NULL);
  expect("SELECT count(DISTINCT key) FROM name", 2);
  expect("SELECT count(*) FROM name WHERE key=(SELECT key FROM name WHERE name='a')", 2);
  /* Independent SHA-384 of 38 framed bytes. NUL is part of the payload. */
  expect("SELECT count(*) FROM name JOIN def USING(key) WHERE name='a'"
         " AND hex(core)='0101010000000A40000000130361006200'"
         " AND hex(type)='01010A40000000'"
         " AND hex(key)='A67D2E7EB156E5551616C75E457861B4F6BE42E93CD1609C"
         "9B0D64623E4BBA4AA7600A83C31E595FAB3C3443ED197954'", 1);
  fresh();
  batch("def raw := \"[0]\"\ncell Choice := yes | no\n"
        "def choice := decode Choice raw\n"
        "def law : Path (Result Choice DecodeFault) choice (Ok Choice DecodeFault yes) := refl\n", NULL);
  query("refs", "choice");
  contains(result, "\"Choice\"");
  contains(result, "\"raw\"");
  query("type", "choice");
  contains(result, "Result Choice DecodeFault");
  save();
  batch("def raw := \"[1]\"\n", "PATH_END");
  contains(fault, "law");
  compare(db, copy);
  batch("def raw := \" [0] \"\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":1");
  rebuilt("def raw := \" [0] \"\ncell Choice := yes | no\n"
          "def choice := decode Choice raw\n"
          "def law : Path (Result Choice DecodeFault) choice (Ok Choice DecodeFault yes) := refl\n");
  run(NULL, db, "rename", "Choice", "Decision", NULL);
  query("type", "choice");
  contains(result, "Result Decision DecodeFault");
  save();
  batch("cell Decision := yes | no | uncertain\n", "DB_REPAIR");
  compare(db, copy);
  fresh();
  current = "text and limits in types";
  batch("def keyText := \"x\"\ndef index : Fin (byteCount (length keyText)) := 0\n", NULL);
  query("refs", "index");
  contains(result, "\"keyText\"");
  save();
  batch("def keyText := \"\"\n", "FIN_RANGE");
  compare(db, copy);
  fresh();
  batch("def duration := 2\n"
        "def lim := limits (millis duration) (bytes 1) (bytes 2) 3 (millis 0)\n"
        "def limitLaw : Path Nat (millisValue (turnTime lim)) duration := refl\n", NULL);
  query("refs", "lim");
  contains(result, "\"duration\"");
  batch("def duration := 1\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  rebuilt("def duration := 1\n"
          "def lim := limits (millis duration) (bytes 1) (bytes 2) 3 (millis 0)\n"
          "def limitLaw : Path Nat (millisValue (turnTime lim)) duration := refl\n");
  save();
  batch("def duration := 0\n", "LIMIT_RANGE");
  contains(fault, "lim");
  compare(db, copy);
  fresh();
  batch("def idText := \"valid\"\ndef agent := Codex idText ReadOnly\n", NULL);
  save();
  batch("def idText := \"--flag\"\n", "AGENT_MODEL");
  compare(db, copy);
  fresh();
  current = "append reservation";
  batch("def endText := \"\"\n", NULL);
  FILE *f = fopen(src, "wb");
  require(f != NULL, "large append");
  fputs("def s := \"", f);
  for (int i = 0; i < 65536; ++i) fputc('a', f);
  fputs("\"\ndef whole := append s endText\n", f);
  require(!ferror(f) && !fclose(f), "finish large append");
  add(src, NULL);
  require(!unlink(src), "remove large append");
  save();
  batch("def endText := \"b\"\n", "TEXT_BOUND");
  contains(fault, "whole");
  compare(db, copy);
  fresh();
  current = "decode target alias replay";
  batch("cell Choice := yes | no\ndef Target : Type 0 := Choice\n"
        "def decoded := decode Target \"[0]\"\n", NULL);
  query("refs", "decoded");
  contains(result, "\"Target\"");
  save();
  batch("def Target : Type 0 := Limits\n", "DB_CONVERSION");
  contains(fault, "decoded");
  compare(db, copy);
  batch("def Target : Type 0 := Nat\n", "DB_CONVERSION");
  contains(fault, "decoded");
  compare(db, copy);
  fresh();
  current = "result monad replay";
  batch("def base : Nat := 1\n"
        "def start : Result Nat DecodeFault := pure base\n"
        "def wrapped : Result Nat DecodeFault := map (fun n => n) "
        "(bind start (fun (n : Nat) => Ok Nat DecodeFault n))\n"
        "def rlaw : Path (Result Nat DecodeFault) wrapped (Ok Nat DecodeFault 1) := refl\n", NULL);
  save();
  batch("def base : Nat := 2\n", "PATH_END");
  contains(fault, "rlaw");
  compare(db, copy);
  batch("def base : Nat := natSub 2 1\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  contains(result, "\"laws\":1");
  rebuilt("def base : Nat := natSub 2 1\n"
          "def start : Result Nat DecodeFault := pure base\n"
          "def wrapped : Result Nat DecodeFault := map (fun n => n) "
          "(bind start (fun (n : Nat) => Ok Nat DecodeFault n))\n"
          "def rlaw : Path (Result Nat DecodeFault) wrapped (Ok Nat DecodeFault 1) := refl\n");
  fresh();
  current = "S4 help codes";
  const char *s4_codes[] = {
    "LEX_TEXT", "LEX_UTF8", "TEXT_BOUND", "LIMIT_RANGE", "AGENT_MODEL", "REFUSE_CODEC"
  };
  for (size_t i = 0; i < sizeof s4_codes / sizeof *s4_codes; ++i) {
    query("why", s4_codes[i]);
    absent(result, "Correct the reported constraint");
  }
  current = "face-restricted system replay";
  batch("def pad : Text := \"a\"\n"
        "def f : (p : Path Text \"\" \"b\") -> Path Text \"x\" \"x\" :=\n"
        "  fun p (i : I) =>\n"
        "    hcomp Text (~i \\/ i) (fun (j : I) => [\n"
        "      ~i -> (fun (_ : Text) => \"x\") (append (p @ i) pad),\n"
        "       i -> \"x\"\n"
        "    ]) \"x\"\n", NULL);
  batch("def pad : Text := \"b\"\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  fresh();
  batch("def pad : Text := \"a\"\n"
        "def f : (p : Path Text \"\" \"b\") -> Path Text \"a\" \"a\" :=\n"
        "  fun p (i : I) =>\n"
        "    hcomp Text (~i \\/ i) (fun (j : I) => [\n"
        "      ~i -> append (p @ i) pad,\n"
        "       i -> pad\n"
        "    ]) pad\n", NULL);
  batch("def pad : Text := append \"\" \"a\"\n", NULL);
  contains(result, "\"checked\":1");
  contains(result, "\"dependent_checks\":0");
  fresh();
  batch("def pad : Text := \"\"\n"
        "def f : (p : Path Text \"a\" \"b\") -> Path Text \"x\" \"x\" :=\n"
        "  fun p (i : I) =>\n"
        "    hcomp Text (~i \\/ i) (fun (j : I) => [\n"
        "      ~i -> (fun (_ : Text) => \"x\") (append (p @ i) pad),\n"
        "       i -> \"x\"\n"
        "    ]) \"x\"\n", NULL);
  save();
  f = fopen(src, "wb");
  require(f != NULL, "face overflow");
  fputs("def pad : Text := \"", f);
  for (int i = 0; i < 65536; ++i) fputc('c', f);
  fputs("\"\n", f);
  require(!ferror(f) && !fclose(f), "finish face overflow");
  add(src, "TEXT_BOUND");
  contains(fault, "f");
  require(!unlink(src), "remove face overflow");
  compare(db, copy);
  fresh();
  current = "large text signature print";
  f = fopen(src, "wb");
  require(f != NULL, "large text signature");
  fputs("def s : Text := \"", f);
  for (int i = 0; i < 32768; ++i) fputc('a', f);
  fputs("\"\ndef law : Path Text s s := refl\n", f);
  require(!ferror(f) && !fclose(f), "finish large text signature");
  add(src, NULL);
  require(!unlink(src), "remove large text signature");
  query("type", "law");
  contains(result, "PathP (fun x => Text)");
  require(strlen(result) > 65536u, "full large signature printed");
  fresh();
  current = "legacy collision precedence";
  run_craft("legacy_append", other);
  write_file(src, "def s : Text := append \"hi\" \"!\"\n");
  run(NULL, other, "add", src, NULL, NULL);
  run(NULL, other, "rename", "append", "oldAppend", NULL);
  write_file(src, "def n : Nat := oldAppend\n");
  run(NULL, other, "add", src, NULL, NULL);
  require(!unlink(src) && !unlink(other), "remove legacy append");
  run_craft("legacy_agent", other);
  write_file(src, "def bot : Agent := Codex \"m\" ReadOnly\n");
  run(NULL, other, "add", src, NULL, NULL);
  run(NULL, other, "find", "Agent", NULL, NULL);
  contains(result, "\"bot\"");
  run(NULL, other, "rename", "Agent", "OldAgent", NULL);
  write_file(src, "def x : OldAgent := mkA\n");
  run(NULL, other, "add", src, NULL, NULL);
  run(NULL, other, "find", "OldAgent", NULL, NULL);
  contains(result, "\"x\"");
  absent(result, "\"bot\"");
  run(NULL, other, "find", "Agent", NULL, NULL);
  contains(result, "\"bot\"");
  absent(result, "\"x\"");
  require(!unlink(src) && !unlink(other), "remove legacy agent");
  current = "storage";
}

static void dialog_replay(void) {
  data_programs(8, 4, 32);
  current = "S8 productivity without a Task";
  batch("def color := red\n"
        "def halt : Option (Prod Prompt Unit) := none\n"
        "def more := some (pair (prompt \"again\") unit)\n"
        "def f : Unit -> Reply -> Option (Prod Prompt Unit) := fun _ _ => fold halt more halt color\n"
        "def d := dialog f unit\n", NULL);
  save();
  batch("def color : Color := hcomp Color i0 (fun (i : I) => []) red\n", "TASK_BOUND");
  contains(fault, "\"d\"");
  compare(db, copy);
  fresh();
  current = "S8 transition read after selecting a new branch";
  const char *branches =
    "def former := prompt \"old\"\n"
    "def latter := prompt \"new\"\n"
    "def keep : Unit -> Reply -> Option (Prod Prompt Unit) := fun s _ => some (pair former s)\n"
    "def change : Unit -> Reply -> Option (Prod Prompt Unit) := fun s _ => some (pair latter s)\n"
    "def route := dialog (flagIf useOld keep change) unit\n";
  char graph[640];
  snprintf(graph, sizeof graph, "def useOld := flagYes\n%s", branches);
  batch(graph, NULL);
  batch("def useOld := flagNo\n", NULL);
  snprintf(graph, sizeof graph, "def useOld := flagNo\n%s", branches);
  rebuilt(graph);
  save();
  batch("def latter : Prompt := hcomp Prompt i0 (fun (i : I) => []) (prompt \"new\")\n", "TASK_BOUND");
  contains(fault, "\"route\"");
  compare(db, copy);
  fresh();
  current = "S8 transitive guard inside a pair";
  batch("def tint := red\n"
        "def shade : Unit -> Color := fun _ => tint\n"
        "def box := pair unit (dialog (fun _ _ => none) (shade unit))\n", NULL);
  save();
  batch("def tint : Color := hcomp Color i0 (fun (i : I) => []) red\n", "TASK_BOUND");
  contains(fault, "\"box\"");
  compare(db, copy);
  batch("def tint := green\n", NULL);
  rebuilt("def tint := green\n"
          "def shade : Unit -> Color := fun _ => tint\n"
          "def box := pair unit (dialog (fun _ _ => none) (shade unit))\n");
  fresh();
  current = "S8 closed dialog state and retained observer scope";
  batch("def Slot : Type 0 := Unit\n"
        "def machine : Slot -> Dialog := fun s => dialog (fun x _ => none) s\n", NULL);
  save();
  batch("def Slot : Type 0 := Option (Task Unit)\n", "DB_CONVERSION");
  contains(fault, "\"machine\"");
  compare(db, copy);
  fresh();
  batch("def Slot : Type 0 := Unit\n"
        "def cap := limits (millis 5) (bytes 8) (bytes 4) 1 (millis 1)\n"
        "def d := dialog (fun _ _ => none) unit\n"
        "def collect : Slot -> Task (Prod (Result (List Reply) Fault) (List Slot)) := fun s =>\n"
        "  watchDialog (Pi \"m\" ReadOnly) (prompt \"input\") cap 0 d s (fun x _ => x) (fun x _ => x)\n",
        NULL);
  save();
  batch("def Slot : Type 0 := Dialog\n", "DB_CONVERSION");
  contains(fault, "\"collect\"");
  compare(db, copy);
  fresh();
  current = "S8 dialog, task and dependent bounds";
  const char *stem =
    "def cap := limits (millis 10) (bytes 12) (bytes 4096) events (millis 3)\n"
    "def p := prompt \"p\"\n"
    "def a := Codex \"fixture-c\" mode\n"
    "def next : Unit -> Reply -> Option (Prod Prompt Unit) := fun s r => some (pair p s)\n"
    "def d := dialog next unit\n"
    "def sample := reply \"x\" (counts none none none none none)\n"
    "def law : Path (Option (Prod Prompt Dialog)) (step d sample) (some (pair p d)) := refl\n"
    "def t := converse a p cap fuel d\n"
    "def w := watchDialog a p cap fuel d unit (fun s _ => s) (fun _ r => r)\n"
    "def sameW : Path (Task (Prod (Result (List Reply) Fault) (List (Result Reply Fault)))) w w := refl\n"
    "def joined := both t w\n";
  char buf[1600];
  snprintf(buf, sizeof buf, "def fuel := 1\ndef events := 1\ndef mode := ReadOnly\n%s", stem);
  batch(buf, NULL);
  query("type", "law");
  contains(result, "dialog (fun");
  require(!strstr(result, "dialog Unit"), "dialog state type is implicit");
  query("type", "sameW");
  contains(result, "watchDialog");
  require(!strstr(result, ") (Result Reply Fault))"), "summary type is implicit");
  expect("SELECT count(*) FROM name JOIN def USING(key) WHERE name='d'"
         " AND hex(type)='01010A4C000000'", 1);
  batch("def fuel := 3\ndef events := 4\n", NULL);
  snprintf(buf, sizeof buf, "def fuel := 3\ndef events := 4\ndef mode := ReadOnly\n%s", stem);
  rebuilt(buf);
  save();
  batch("def fuel := 33\n", "TASK_BOUND");
  contains(fault, "\"joined\"");
  compare(db, copy);
  batch("def fuel := 65\n", "TASK_BOUND");
  compare(db, copy);
  batch("def mode := WorkspaceWrite\n", "TASK_INTERFERENCE");
  compare(db, copy);
  batch("def events := 4096\ndef fuel := 16\n", "TASK_BOUND");
  compare(db, copy);
  batch("def next : Unit -> Reply -> Option (Prod Prompt Unit) := fun _ _ => none\n",
        "PATH_END");
  compare(db, copy);
  batch("def fuel := 0\ndef mode := WorkspaceWrite\n", NULL);
  snprintf(buf, sizeof buf, "def fuel := 0\ndef events := 4\ndef mode := WorkspaceWrite\n%s", stem);
  rebuilt(buf);
  query("refs", "sameW");
  require(!strstr(result, "\"p\""), "zero fuel drops the endpoint-only prompt");
  batch("def fuel := 2\ndef mode := ReadOnly\n", NULL);
  snprintf(buf, sizeof buf, "def fuel := 2\ndef events := 4\ndef mode := ReadOnly\n%s", stem);
  rebuilt(buf);
  query("refs", "sameW");
  contains(result, "\"p\"");
  fresh();
  current = "endpoint reads appear under a binder";
  const char *under =
    "def cap := limits (millis 8) (bytes 12) (bytes 4) 1 (millis 2)\n"
    "def p := prompt \"next\"\n"
    "def transition : Unit -> Reply -> Option (Prod Prompt Unit) := fun s _ => some (pair p s)\n"
    "def call := converse (Pi \"fixture\" ReadOnly) (prompt \"first\") cap turns (dialog transition unit)\n"
    "def walk : (x : Unit) -> Path (Task (Result (List Reply) Fault)) call call := fun x => refl\n";
  snprintf(buf, sizeof buf, "def turns := 0\n%s", under);
  batch(buf, NULL);
  batch("def turns := 2\n", NULL);
  snprintf(buf, sizeof buf, "def turns := 2\n%s", under);
  rebuilt(buf);
  query("refs", "walk");
  contains(result, "\"p\"");
  batch("def turns := 0\n", NULL);
  snprintf(buf, sizeof buf, "def turns := 0\n%s", under);
  rebuilt(buf);
  fresh();
  current = "S8 dialog Entry resource replay";
  batch("def n := 1\n"
        "def cap := limits (millis 12) (bytes 16) (bytes 65536) 256 (millis 1)\n"
        "def q := prompt \"q\"\n"
        "def f : Unit -> Reply -> Option (Prod Prompt Unit) := fun s _ => some (pair q s)\n"
        "def t := converse (Pi \"demo\" ReadOnly) q cap n (dialog f unit)\n"
        "def main := entry (inputLimits 0 (bytes 0)) "
        "(fun _ => then t (fun _ => done (exit \"ok\" Success)))\n", NULL);
  save();
  batch("def n := 2\n", "WASM_RESERVE");
  contains(fault, "\"main\"");
  compare(db, copy);
  fresh();
  current = "S8 session storage counts against the Task quota";
  batch("def fuel := 31\n"
        "def cap := limits (millis 10) (bytes 1) (bytes 4095) 4096 (millis 3)\n"
        "def q := prompt \"q\"\n"
        "def d := dialog (fun s _ => some (pair q s)) unit\n"
        "def t := converse (Pi \"demo\" ReadOnly) q cap fuel d\n", NULL);
  save();
  batch("def fuel := 32\n", "TASK_BOUND");
  contains(fault, "\"t\"");
  compare(db, copy);
  fresh();
  current = "S8 dialog fold demand after changing the accumulator";
  batch("def p := prompt \"x\"\n"
        "def cap := limits (millis 5) (bytes 8) (bytes 4) 1 (millis 1)\n"
        "def d := dialog (fun s _ => some (pair p s)) unit\n"
        "def duplicate : Reply -> List Reply -> List Reply := fun r xs => cons r (cons r xs)\n"
        "def grow : Reply -> List Reply -> List Reply := fun r xs => cons r xs\n"
        "def empty : List Reply := []\n"
        "def view : List Reply -> Exit := fun xs =>\n"
        "  exit (fold (fun r _ => text r) \"\" (fold grow empty xs)) Success\n"
        "def main := entry (inputLimits 0 (bytes 0)) (fun _ =>\n"
        "  map (fun rs => fold view (fun _ => exit \"\" HandledFailure) rs)\n"
        "  (converse (Pi \"p\" ReadOnly) p cap 4 d))\n", NULL);
  save();
  batch("def grow : Reply -> List Reply -> List Reply := fun r xs => fold duplicate [r] xs\n",
        "REFUSE_RESIDUAL");
  contains(fault, "\"main\"");
  compare(db, copy);
  fresh();
}

int main(int argc, char **argv) {
  require(mkdtemp(dir) != NULL, "private database directory");
  file_path(db, "parley.db");
  file_path(src, "input.lang");
  file_path(copy, "saved.db");
  file_path(other, "other.db");
  file_path(out, "stdout");
  file_path(err, "stderr");
  if (argc == 2 && !strcmp(argv[1], "s8")) {
    dialog_replay();
    require(!unlink(out) && !unlink(err) && !unlink(copy) && !rmdir(dir), "S8 cleanup");
    printf("S8 storage: %d commands, %d expected refusals, %d assertions, 0 failures\n",
           runs, refusals, assertions);
    return 0;
  }
  identity();
  graph();
  capacity();
  queries();
  damaged_rename();
  damage();
  obligations();
  faults();
  review_regressions();
  programs();
  printf("S3 controls: %d commands, %d expected refusals, %d assertions before cleanup\n",
         runs, refusals, assertions);
  require(!fflush(stdout), "flush S3 counts before fork");
  data_programs(4, 8, 49);
  data_replay();
  erased_data();
  data_programs(5, 5, 71);
  task_replay();
  data_programs(6, 3, 3);
  workflow_replay();
  require(!unlink(out) && !unlink(err) && !unlink(copy), "remove test files");
  require(!rmdir(dir), "no sidecars left");
  printf("storage: %d commands, %d expected refusals, %d assertions, 0 failures\n",
         runs, refusals, assertions);
  return 0;
}
