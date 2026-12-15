/* SQLite connection and schema, ported from errand-lang src/db/db.c.
   See docs/STORAGE.md for the pin and on-disk invariants. */
#include "db/internal.h"

#define STR_INNER(x) #x
#define STR(x) STR_INNER(x)

/* Keep the historical, content-addressed graph separate from its live
   occurrence bindings. No definition is updated when a name moves. */
static const char schema[] =
  "CREATE TABLE def("
  " key BLOB PRIMARY KEY CHECK(length(key)=48),"
  " core BLOB NOT NULL CHECK(length(core)>0),"
  " type BLOB NOT NULL CHECK(length(type)>0)) STRICT, WITHOUT ROWID;"
  "CREATE TABLE name("
  " id INTEGER PRIMARY KEY CHECK(id>0), namespace TEXT NOT NULL CHECK(namespace='program'),"
  " name TEXT NOT NULL CHECK(length(name)>0), key BLOB NOT NULL REFERENCES def(key),"
  " labels BLOB NOT NULL, guards BLOB NOT NULL, tag BLOB NOT NULL CHECK(length(tag)=48),"
  " UNIQUE(namespace,name)) STRICT;"
  "CREATE TABLE member(symbol TEXT NOT NULL,owner INTEGER NOT NULL REFERENCES name(id),"
  " PRIMARY KEY(symbol,owner)) STRICT, WITHOUT ROWID;"
  "CREATE TABLE dep(src BLOB NOT NULL REFERENCES def(key),"
  " dst BLOB NOT NULL REFERENCES def(key),"
  " kind TEXT NOT NULL CHECK(kind IN ('explicit','conversion')),"
  " PRIMARY KEY(src,dst,kind), CHECK(src!=dst)) STRICT, WITHOUT ROWID;"
  "CREATE INDEX reverse_dep ON dep(dst,src);"
  "CREATE TABLE link(owner INTEGER NOT NULL REFERENCES name(id),"
  " ord INTEGER NOT NULL CHECK(ord>=0), target INTEGER NOT NULL REFERENCES name(id),"
  " in_type INTEGER NOT NULL CHECK(in_type IN (0,1)),"
  " PRIMARY KEY(owner,ord), CHECK(owner!=target)) STRICT, WITHOUT ROWID;"
  "CREATE INDEX reverse_link ON link(target,owner);"
  "CREATE TABLE law(owner BLOB PRIMARY KEY REFERENCES def(key),"
  " statement BLOB NOT NULL, proof BLOB NOT NULL) STRICT, WITHOUT ROWID;"
  "CREATE TABLE obligation(owner BLOB NOT NULL REFERENCES def(key),"
  " kind TEXT NOT NULL CHECK(kind IN ('conversion','budget','contract')),"
  " evidence BLOB NOT NULL, PRIMARY KEY(owner,kind)) STRICT, WITHOUT ROWID;"
  "CREATE TABLE state(singleton INTEGER PRIMARY KEY CHECK(singleton=1),"
  " revision INTEGER NOT NULL CHECK(revision>=0),digest BLOB NOT NULL CHECK(length(digest)=48),"
  " tag BLOB NOT NULL CHECK(length(tag)=48)) STRICT;"
  "INSERT INTO state VALUES(1,0,zeroblob(48),zeroblob(48));"
  "PRAGMA application_id=" STR(DB_APP_ID) ";"
  "PRAGMA user_version=" STR(DB_FORMAT) ";";

int db_error(Store *s, const char *code, const char *context) {
  return diag_fail(&s->diag, code, s->subject ? s->subject : s->op, "%s", context);
}

int sql_error(Store *s, int rc, const char *op) {
  const char *code;
  switch (rc & 255) {
    case SQLITE_OK: return 1;
    case SQLITE_BUSY: case SQLITE_LOCKED: code = "DB_BUSY"; break;
    case SQLITE_FULL: code = "DB_FULL"; break;
    case SQLITE_NOTADB: case SQLITE_CORRUPT: case SQLITE_FORMAT:
    case SQLITE_SCHEMA: case SQLITE_ERROR: code = "DB_CORRUPT"; break;
    case SQLITE_CANTOPEN: case SQLITE_PERM: code = "DB_OPEN"; break;
    case SQLITE_CONSTRAINT: case SQLITE_MISMATCH: code = "DB_CONSTRAINT"; break;
    case SQLITE_INTERRUPT: case SQLITE_ABORT: code = "DB_INTERRUPTED"; break;
    case SQLITE_NOMEM: case SQLITE_TOOBIG: code = "DB_LIMIT"; break;
    default: code = "DB_IO"; break;
  }
  return diag_fail(&s->diag, code, s->subject ? s->subject : s->op,
                   "%s (SQLite %d, %s)", op, rc, sqlite3_errstr(rc));
}

void *db_alloc(Store *s, size_t n) {
  void *p = arena_alloc(&s->arena, n ? n : 1);
  if (!p) db_error(s, "DB_LIMIT", "storage arena exhausted");
  return p;
}

int sql_exec(Store *s, const char *sql, const char *op) {
  return sql_error(s, sqlite3_exec(s->db, sql, NULL, NULL, NULL), op);
}

sqlite3_stmt *sql_prepare(Store *s, const char *sql) {
  sqlite3_stmt *st = NULL;
  if (!sql_error(s, sqlite3_prepare_v2(s->db, sql, -1, &st, NULL), "prepare statement"))
    return NULL;
  return st;
}

int sql_done(Store *s, sqlite3_stmt *st, int rc, const char *op) {
  int end = sqlite3_finalize(st);
  if (rc != SQLITE_DONE && rc != SQLITE_ROW && rc != SQLITE_OK)
    return sql_error(s, rc, op);
  return sql_error(s, end, op) && !s->diag.set;
}

int bind_key(sqlite3_stmt *st, int i, const Key *key) {
  return sqlite3_bind_blob(st, i, key->bytes, DB_KEY_BYTES, SQLITE_STATIC);
}

int bind_blob(sqlite3_stmt *st, int i, Blob b) {
  return sqlite3_bind_blob(st, i, b.len ? b.data : (const Byte *)"", (int)b.len, SQLITE_STATIC);
}

int get_key(sqlite3_stmt *st, int i, Key *key) {
  if (sqlite3_column_type(st, i) != SQLITE_BLOB)
    return 0;
  const void *p = sqlite3_column_blob(st, i);
  if (p == NULL || sqlite3_column_bytes(st, i) != DB_KEY_BYTES)
    return 0;
  memcpy(key->bytes, p, DB_KEY_BYTES);
  return 1;
}

Blob get_blob(Store *s, sqlite3_stmt *st, int i) {
  Blob b = {NULL, 0};
  if (sqlite3_column_type(st, i) != SQLITE_BLOB) {
    db_error(s, "DB_CORRUPT", "invalid binary column");
    return b;
  }
  const void *p = sqlite3_column_blob(st, i);
  int n = sqlite3_column_bytes(st, i);
  if (n < 0 || n > (int)DB_BYTES || (n && !p)) {
    db_error(s, "DB_CORRUPT", "invalid binary column");
    return b;
  }
  Byte *a = db_alloc(s, (size_t)n);
  if (!a) return b;
  if (n) memcpy(a, p, (size_t)n);
  b.data = a;
  b.len = (size_t)n;
  return b;
}

static int number(Store *s, const char *sql, sqlite3_int64 *value) {
  sqlite3_stmt *st = sql_prepare(s, sql);
  if (!st) return 0;
  int rc = sqlite3_step(st);
  if (rc == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER)
    *value = sqlite3_column_int64(st, 0);
  else if (rc == SQLITE_DONE || rc == SQLITE_ROW)
    db_error(s, "DB_CORRUPT", "missing integer in database header");
  return sql_done(s, st, rc, sql);
}

/* Schema creation shares the admission transaction. Check the header
   under the same lock used to populate the graph. */
int db_open(Store *s, const char *path, int create, int write) {
  int flags = write ? SQLITE_OPEN_READWRITE : SQLITE_OPEN_READONLY;
  sqlite3_int64 fk = 0, app = 0, version = 0, tables = 0;
  if (sqlite3_threadsafe() != 0 || sqlite3_libversion_number() != 3054001)
    return db_error(s, "DB_VERSION", "use the pinned single-thread SQLite");
  if (!path[0] || !strcmp(path, ":memory:"))
    return db_error(s, "DB_OPEN", "expected a file path");
  if (create) flags |= SQLITE_OPEN_CREATE;
  int rc = sqlite3_open_v2(path, &s->db, flags, NULL);
  if (rc != SQLITE_OK) return sql_error(s, rc, "open database");
  sqlite3_limit(s->db, SQLITE_LIMIT_LENGTH, 3 * DB_BYTES);
  if (!sql_error(s, sqlite3_busy_timeout(s->db, 250), "set lock timeout") ||
      !sql_exec(s, "PRAGMA trusted_schema=OFF", "disable trusted schema") ||
      !sql_exec(s, "PRAGMA foreign_keys=ON", "enable foreign keys") ||
      !number(s, "PRAGMA foreign_keys", &fk)) return 0;
  if (fk != 1) return db_error(s, "DB_CONSTRAINT", "foreign keys disabled");
  if (!sql_exec(s, write ? "BEGIN IMMEDIATE" : "BEGIN", "begin snapshot") ||
      !number(s, "PRAGMA application_id", &app) ||
      !number(s, "PRAGMA user_version", &version)) return 0;
  if (!version && !app && create) {
    if (!number(s, "SELECT count(*) FROM sqlite_schema", &tables)) return 0;
    if (tables) return db_error(s, "DB_VERSION", "unversioned database is not empty");
    if (!sql_exec(s, schema, "create schema")) return 0;
    s->created = 1;
  } else if (app != DB_APP_ID || version != DB_FORMAT) {
    return db_error(s, "DB_VERSION", "unknown application or schema version");
  }
  return read_state(s);
}

int db_close(Store *s) {
  if (!s->db) return 1;
  if (!sqlite3_get_autocommit(s->db)) sql_exec(s, "ROLLBACK", "abort transaction");
  int rc = sqlite3_close(s->db);
  s->db = NULL;
  return sql_error(s, rc, "close database");
}
