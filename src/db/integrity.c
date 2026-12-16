/* Definition keys cover the checked terms and types. This second digest
   detects a torn or edited projection, including missing evidence and old
   rows. It is a consistency check, not a signature by an external party. */
#include <openssl/evp.h>
#include "db/internal.h"

static int digest(EVP_MD_CTX *ctx, const void *p, size_t n) {
  return !n || (p && EVP_DigestUpdate(ctx, p, n));
}

static int number(EVP_MD_CTX *ctx, uint64_t x) {
  Byte b[8];
  for (int i = 7; i >= 0; --i) {
    b[i] = (Byte)x;
    x >>= 8;
  }
  return digest(ctx, b, sizeof b);
}

static int finish(EVP_MD_CTX *ctx, Key *key, int ok) {
  unsigned len = 0;
  ok = ok && EVP_DigestFinal_ex(ctx, key->bytes, &len) && len == DB_KEY_BYTES;
  EVP_MD_CTX_free(ctx);
  return ok;
}

/* Keep the label check local to one row. A rename touches no dependent. */
int name_tag(Store *s, sqlite3_int64 id, const char *name, const Key *key,
             Blob labels, Blob guards, Key *tag) {
  static const char domain[] = "parley.name\0\1";
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha384(), NULL) &&
           digest(ctx, domain, sizeof domain - 1) && number(ctx, (uint64_t)id) &&
           number(ctx, strlen(name)) && digest(ctx, name, strlen(name)) &&
           digest(ctx, key->bytes, DB_KEY_BYTES) && number(ctx, labels.len) &&
           digest(ctx, labels.data, labels.len) && number(ctx, guards.len) &&
           digest(ctx, guards.data, guards.len);
  return finish(ctx, tag, ok) || db_error(s, "DB_ENCODING", "name checksum failed");
}

/* Each row has a marker, a fixed column count and tagged, framed fields.
   The order is by primary key, independent of SQLite page layout. */
static int rows(Store *s, EVP_MD_CTX *ctx, const char *sql) {
  sqlite3_stmt *st = sql_prepare(s, sql);
  if (!st) return 0;
  int rc, ok = 1;
  int columns = sqlite3_column_count(st);
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    ok = number(ctx, (uint64_t)columns);
    for (int i = 0; ok && i < columns; ++i) {
      int type = sqlite3_column_type(st, i);
      ok = number(ctx, (uint64_t)type);
      if (type == SQLITE_INTEGER)
        ok = ok && number(ctx, (uint64_t)sqlite3_column_int64(st, i));
      else if (type == SQLITE_TEXT || type == SQLITE_BLOB) {
        const void *p = sqlite3_column_blob(st, i);
        int len = sqlite3_column_bytes(st, i);
        ok = ok && len >= 0 && number(ctx, (uint64_t)len) && digest(ctx, p, (size_t)len);
      } else if (type != SQLITE_NULL) ok = 0;
    }
    if (!ok) break;
  }
  return sql_done(s, st, rc, "read stored evidence") && ok && number(ctx, 0);
}

/* The schema and state are small. Check these even for a rename,
   without visiting the incoming links or hashing the whole graph. */
static int state_tag(Store *s, sqlite3_int64 revision, Key *out) {
  static const char domain[] = "parley.state\0\1";
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha384(), NULL) &&
           digest(ctx, domain, sizeof domain - 1) && number(ctx, (uint64_t)revision) &&
           digest(ctx, s->root.bytes, DB_KEY_BYTES) &&
           rows(s, ctx, "SELECT type,name,tbl_name,sql FROM sqlite_schema ORDER BY type,name");
  return finish(ctx, out, ok) || db_error(s, "DB_CORRUPT", "cannot read schema checksum");
}

int read_state(Store *s) {
  sqlite3_stmt *st = sql_prepare(s, "SELECT revision,digest,tag FROM state WHERE singleton=1");
  if (!st) return 0;
  Key tag, actual;
  int rc = sqlite3_step(st);
  int ok = rc == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER &&
           get_key(st, 1, &s->root) && get_key(st, 2, &tag);
  if (ok) s->revision = sqlite3_column_int64(st, 0);
  if (!sql_done(s, st, rc, "read state")) return 0;
  if (!ok || s->revision < 0) return db_error(s, "DB_CORRUPT", "invalid state");
  if (s->created) return 1;
  return (state_tag(s, s->revision, &actual) && same_key(&tag, &actual)) ||
         db_error(s, "DB_CORRUPT", "schema or revision checksum mismatch");
}

int advance_revision(Store *s) {
  Key tag;
  if (s->revision == INT64_MAX) return db_error(s, "DB_LIMIT", "revision limit");
  if (!state_tag(s, s->revision + 1, &tag)) return 0;
  sqlite3_stmt *st = sql_prepare(s, "UPDATE state SET revision=revision+1,digest=?2,tag=?3"
                                   " WHERE revision=?1");
  if (!st) return 0;
  int rc = sqlite3_bind_int64(st, 1, s->revision);
  if (rc == SQLITE_OK) rc = bind_key(st, 2, &s->root);
  if (rc == SQLITE_OK) rc = bind_key(st, 3, &tag);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (!sql_done(s, st, rc, "advance revision")) return 0;
  return sqlite3_changes(s->db) == 1 || db_error(s, "DB_CONFLICT", "stale snapshot revision");
}

static int checksum(Store *s, Key *out) {
  static const char domain[] = "parley.graph\0\1";
  const char *tables[] = {
    "SELECT key,core,type FROM def ORDER BY key",
    "SELECT id,namespace,key,labels,guards FROM name ORDER BY id",
    "SELECT symbol,owner FROM member ORDER BY symbol,owner",
    "SELECT src,dst,kind FROM dep ORDER BY src,dst,kind",
    "SELECT owner,ord,target,in_type FROM link ORDER BY owner,ord",
    "SELECT owner,statement,proof FROM law ORDER BY owner",
    "SELECT owner,kind,evidence FROM obligation ORDER BY owner,kind"
  };
  EVP_MD_CTX *ctx = EVP_MD_CTX_new();
  int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha384(), NULL) &&
           digest(ctx, domain, sizeof domain - 1);
  for (size_t i = 0; ok && i < sizeof tables / sizeof *tables; ++i)
    ok = rows(s, ctx, tables[i]);
  return finish(ctx, out, ok) || db_error(s, "DB_CORRUPT", "cannot read graph checksum");
}

int check_snapshot(Store *s) {
  if (s->created) return 1;
  s->subject = "snapshot";
  Key actual;
  if (!checksum(s, &actual) || !same_key(&actual, &s->root))
    return db_error(s, "DB_CORRUPT", "graph or evidence checksum mismatch");
  sqlite3_stmt *st = sql_prepare(s, "SELECT evidence FROM obligation WHERE kind='budget'");
  if (!st) return 0;
  int rc;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    if (sqlite3_column_type(st, 0) != SQLITE_BLOB) {
      db_error(s, "DB_CORRUPT", "invalid budget evidence");
      break;
    }
    Blob b = {(const Byte *)sqlite3_column_blob(st, 0), (size_t)sqlite3_column_bytes(st, 0)};
    if (!valid_budget_blob(b)) {
      db_error(s, "DB_CORRUPT", "invalid budget evidence");
      break;
    }
  }
  return sql_done(s, st, rc, "verify budget evidence");
}

int seal_snapshot(Store *s) {
  return checksum(s, &s->root);
}
