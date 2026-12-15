/* Compiled only into build/dbfail. Run in a disposable dbtool directory.
   All calls, including those on the second connection, are serialized. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <unistd.h>
#include <stdlib.h>
#include "db/internal.h"

static const char *mode;
static int keys;

uint32_t db_count_limit(void) {
  return !strcmp(mode, "capacity") ? 5u : DB_LIMIT;
}

static const sqlite3_io_methods *original;
static sqlite3_io_methods methods;

/* Fail the first database sync. Restore the original methods immediately
   so SQLite can recover from its rollback journal. */
static int fail_sync(sqlite3_file *file, int flags) {
  (void)flags;
  file->pMethods = original;
  return SQLITE_IOERR_FSYNC;
}

static int read_key(sqlite3 *db, sqlite3_int64 id, Key *key) {
  sqlite3_stmt *st = NULL;
  int ok = sqlite3_prepare_v2(db, "SELECT key FROM name WHERE id=?1", -1, &st, NULL) == SQLITE_OK &&
           sqlite3_bind_int64(st, 1, id) == SQLITE_OK &&
           sqlite3_step(st) == SQLITE_ROW && get_key(st, 0, key);
  return sqlite3_finalize(st) == SQLITE_OK && ok;
}

static int isolation(Store *s) {
  sqlite3 *reader = NULL;
  int ok = sqlite3_open_v2(sqlite3_db_filename(s->db, "main"), &reader,
                           SQLITE_OPEN_READONLY, NULL) == SQLITE_OK;
  for (uint32_t i = 0; ok && i < s->count; ++i) {
    Node *n = &s->nodes[i];
    Key a, b;
    ok = n->changed && read_key(reader, n->id, &a) && same_key(&a, &n->old_key) &&
         read_key(s->db, n->id, &b) && same_key(&b, &n->key) && !same_key(&a, &b);
  }
  return sqlite3_close(reader) == SQLITE_OK && ok;
}

static int interrupt_once(void *data) {
  int *sent = data;
  if (*sent) return 0;
  *sent = 1;
  return 1;
}

int db_test(Store *s, const char *event, Node *n) {
  if (!strcmp(event, "copied") && !strcmp(mode, "cut"))
    return sql_error(s, SQLITE_INTERRUPT, "before snapshot publication");
  if (!strcmp(event, "conv_blob")) {
    if (!strcmp(mode, "conv_oom")) {
      s->arena.limit_bytes = s->arena.used_bytes;
      while (arena_alloc(&s->arena, 1)) {}
    }
    return 1;
  }
  if (!strcmp(event, "key")) {
    if (!strcmp(mode, "collision") && ++keys == 2) {
      if (!n->changed || same_blob(n->core, n->old_core)) return 0;
      n->key = n->old_key;
    }
    return 1;
  }
  if (strcmp(event, "publish")) return 0;
  if (!strcmp(mode, "capacity")) return 1;
  if (!strcmp(mode, "reader")) return isolation(s);
  if (!strcmp(mode, "constraint"))
    return sql_exec(s, "INSERT INTO link VALUES(1,999999,999999,0)", "injected foreign key");
  if (!strncmp(mode, "stale=", 6)) {
    sqlite3_int64 old = strtoll(mode + 6, NULL, 10);
    if (old >= s->revision) return 0;
    s->revision = old;
    return 1;
  }
  if (!strcmp(mode, "interrupt")) {
    static int sent;
    sqlite3_progress_handler(s->db, 1, interrupt_once, &sent);
    return 1;
  }
  if (!strcmp(mode, "full"))
    return sql_exec(s, "PRAGMA max_page_count=1;"
                       "CREATE TABLE fill(payload BLOB);"
                       "INSERT INTO fill VALUES(zeroblob(1048576))", "grow full volume");
  if (!strcmp(mode, "io")) {
    sqlite3_file *file = NULL;
    if (sqlite3_file_control(s->db, "main", SQLITE_FCNTL_FILE_POINTER, &file) != SQLITE_OK ||
        !file || !file->pMethods) return 0;
    original = file->pMethods;
    methods = *original;
    methods.xSync = fail_sync;
    file->pMethods = &methods;
    return 1;
  }
  if (!strcmp(mode, "crash")) {
    if (sqlite3_db_cacheflush(s->db) != SQLITE_OK) return 0;
    _exit(86);
  }
  return db_error(s, "TEST_UNREACHED", "fault injection did not run");
}

static int craft_db(const char *variant, const char *path) {
  /* Build a valid-checksum SQLite DB carrying malformed Family/Ctor/Field bytes
     so build/langc must reject it during decode_node with DB_CORRUPT. */
  Byte core[128];
  Byte labels[64];
  Byte type[2] = {1, 0};
  size_t cl = 0, ll = 0;
  /* Helpers to append bytes cleanly. */
#define PUT(buf, len, ...) do { \
    const Byte tmp_[] = {__VA_ARGS__}; \
    memcpy((buf) + (len), tmp_, sizeof tmp_); \
    (len) += sizeof tmp_; \
  } while (0)
  if (!strcmp(variant, "ends")) {
    /* 1 family, 1 ctor, 1 field with path=1 and ends={99,99} (>= j=0) */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 1);
    PUT(core, cl, 0x0a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 99, 99, 0);
    PUT(core, cl, 0, 0, 0);
    PUT(labels, ll, 0, 1, 'C', 1, 'x');
  } else if (!strcmp(variant, "fun_arity")) {
    /* 1 field with fun=1, fun_arity=2, type=CORE_INEG(CORE_IZERO) */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 1);
    PUT(core, cl, 0x10, 0x0e, 0, 1, 2, 0, 0, 0, 0);
    PUT(core, cl, 0, 0, 0);
    PUT(labels, ll, 0, 1, 'C', 1, 'x');
  } else if (!strcmp(variant, "fun_zero")) {
    /* 1 field with fun=1, fun_arity=0 */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 1);
    PUT(core, cl, 0x0a, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0);
    PUT(core, cl, 0, 0, 0);
    PUT(labels, ll, 0, 1, 'C', 1, 'x');
  } else if (!strcmp(variant, "flag_gt1")) {
    /* is_cocell_pos = 2 (> 1) */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 2);
    PUT(core, cl, 0, 0, 0, 0, 0);
    PUT(labels, ll, 0, 1, 'C');
  } else if (!strcmp(variant, "pt_boundary")) {
    /* interval_count=0 with non-NULL boundary (CORE_NAT 0) */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 0, 0, 0x04, 0,0,0,0,0,0,0,0, 0);
    PUT(labels, ll, 0, 1, 'C');
  } else if (!strcmp(variant, "bad_boundary")) {
    /* interval_count=1 with non-OP_SYSTEM boundary (CORE_NAT 0) */
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 0, 1, 0x04, 0,0,0,0,0,0,0,0, 0);
    PUT(labels, ll, 0, 1, 'C');
  } else if (!strcmp(variant, "ctor_underflow")) {
    /* 2 families in one block with inverted first_ctor (1 then 0-ctor) */
    PUT(core, cl, 1, 2, 0, 2, 2);
    PUT(core, cl, 0, 0, 1, 1, 0,0,0,0,0,0,0,0, 0, 2, 0);
    PUT(core, cl, 0, 0, 0,    0,0,0,0,0,0,0,0, 0, 2, 0);
    PUT(core, cl, 0, 0, 0, 0);
    PUT(core, cl, 0, 0, 0, 0, 0);
    PUT(labels, ll, 0, 2, 'F', '2', 2, 'c', '0', 2, 'c', '1');
  } else if (!strcmp(variant, "outside_block")) {
    /* family 0 declares block_first=1, block_count=1 (excludes itself) */
    PUT(core, cl, 1, 2, 0, 2, 2);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 1, 1, 0);
    PUT(core, cl, 0, 0, 1, 1, 0,0,0,0,0,0,0,0, 1, 1, 0);
    PUT(core, cl, 0, 0, 0, 0);
    PUT(core, cl, 1, 0, 0, 0, 0);
    PUT(labels, ll, 0, 2, 'F', '2', 2, 'c', '0', 2, 'c', '1');
  } else if (!strcmp(variant, "sort_oob")) {
    /* 2 separate 1-sort blocks; family 0 has recursive field with has_sort=1 pointing to local family 1 */
    PUT(core, cl, 1, 2, 0, 2, 2);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 0, 1, 1, 0,0,0,0,0,0,0,0, 1, 1, 0);
    PUT(core, cl, 0, 1, 0x0a, 0x07, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0);
    PUT(core, cl, 1, 0, 0, 0, 0);
    PUT(labels, ll, 0, 2, 'F', '2', 2, 'c', '0', 1, 'x', 2, 'c', '1');
  } else if (!strcmp(variant, "ctor_owner")) {
    /* 2 families with 1 ctor each, but ctor 0 claims family 1 */
    PUT(core, cl, 1, 2, 0, 2, 2);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 0, 1, 1, 0,0,0,0,0,0,0,0, 1, 1, 0);
    PUT(core, cl, 1, 0, 0, 0);
    PUT(core, cl, 1, 0, 0, 0, 0);
    PUT(labels, ll, 0, 2, 'F', '2', 2, 'c', '0', 2, 'c', '1');
  } else {
    return 2;
  }
#undef PUT
  Store s = {0};
  s.op = "craft";
  s.subject = path;
  arena_init(&s.arena, (size_t)1 << 24);
  Blob c = {core, cl}, t = {type, sizeof type}, l = {labels, ll}, g = {NULL, 0};
  Key key, tag;
  int ok = db_open(&s, path, 1, 1) && hash_def(c, t, &key) &&
           name_tag(&s, 1, "Bad", &key, l, g, &tag);
  if (ok) {
    sqlite3_stmt *st = sql_prepare(&s, "INSERT INTO def(key,core,type) VALUES(?1,?2,?3)");
    int rc = st ? bind_key(st, 1, &key) : SQLITE_ERROR;
    if (rc == SQLITE_OK) rc = bind_blob(st, 2, c);
    if (rc == SQLITE_OK) rc = bind_blob(st, 3, t);
    if (rc == SQLITE_OK) rc = sqlite3_step(st);
    ok = st && sql_done(&s, st, rc, "craft def");
  }
  if (ok) {
    sqlite3_stmt *st = sql_prepare(&s,
      "INSERT INTO name(id,namespace,name,key,labels,guards,tag) VALUES(1,'program','Bad',?1,?2,?3,?4)");
    int rc = st ? bind_key(st, 1, &key) : SQLITE_ERROR;
    if (rc == SQLITE_OK) rc = bind_blob(st, 2, l);
    if (rc == SQLITE_OK) rc = bind_blob(st, 3, g);
    if (rc == SQLITE_OK) rc = bind_key(st, 4, &tag);
    if (rc == SQLITE_OK) rc = sqlite3_step(st);
    ok = st && sql_done(&s, st, rc, "craft name");
  }
  if (ok) ok = seal_snapshot(&s) && advance_revision(&s) && sql_exec(&s, "COMMIT", "commit craft");
  int closed = db_close(&s);
  arena_release(&s.arena);
  return (ok && closed) ? 0 : 1;
}

int main(int argc, char **argv) {
  if (argc < 3) return 2;
  mode = argv[1];
  if (!strncmp(mode, "craft=", 6))
    return argc == 3 ? craft_db(mode + 6, argv[2]) : 2;
  return db_command(argc - 1, argv + 1);
}
