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
  /* Give the wire decoder a snapshot with valid checksums so a refusal
     must come from the contents, not the outer framing. */
  Byte core[128];
  Byte labels[64];
  Byte type[64] = {1, 0};
  Byte budget[64];
  size_t cl = 0, ll = 0, tl = 2, bl = 0;
  int has_budget = 0;
  /* Helpers to append bytes cleanly. */
#define PUT(buf, len, ...) do { \
    const Byte tmp_[] = {__VA_ARGS__}; \
    memcpy((buf) + (len), tmp_, sizeof tmp_); \
    (len) += sizeof tmp_; \
  } while (0)
  if (!strncmp(variant, "text_", 5)) {
    /* Same annotation as the NUL vector. The final zero closes the
       erased premise list. Only the body differs across cases. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0x40, 0, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0x40, 0, 0, 0);
    if (!strcmp(variant, "text_valid")) PUT(core, cl, 0x13, 3, 'a', 0, 'b');
    else if (!strcmp(variant, "text_utf8")) PUT(core, cl, 0x13, 3, 0xed, 0xa0, 0x80);
    else if (!strcmp(variant, "text_length")) PUT(core, cl, 0x13, 0x81, 0, 'a');
    else if (!strcmp(variant, "text_short")) PUT(core, cl, 0x13, 5, 'a');
    else if (!strcmp(variant, "text_large")) PUT(core, cl, 0x13, 0x81, 0x80, 4);
    else if (!strcmp(variant, "text_arity")) PUT(core, cl, 0x0a, 0x41, 0, 0, 1, 0x13, 0);
    else if (!strcmp(variant, "text_inst")) PUT(core, cl, 0x0a, 0x41, 1, 0, 2, 0x13, 0, 0x13, 0);
    else if (!strcmp(variant, "text_field")) PUT(core, cl, 0x0a, 0x41, 0, 1, 2, 0x13, 0, 0x13, 0);
    else if (!strcmp(variant, "text_proj")) {
      /* promptText selects field 0. Field 1 does not exist. */
      PUT(core, cl, 0x0a, 42, 0, 15, 1, 1, 0x0a, 19, 0, 15, 0, 1, 0x13, 0);
    } else if (!strcmp(variant, "text_agent_proj")) {
      /* Agent has 3 constructors; OP_PROJ on Antigravity (ctor 26) is illegal. */
      PUT(core, cl, 0x0a, 42, 0, 26, 0, 1,
          0x0a, 19, 0, 28, 0, 2, 0x13, 1, 'a', 0x0a, 19, 0, 24, 0, 0);
    }
    else return 2;
    PUT(core, cl, 0);
  } else if (!strncmp(variant, "task_", 5)) {
    /* Use the independent Task vector as the positive decoder control. */
    Byte tag = 0x46, inst = 0, field = 0, argc = 2;
    if (!strcmp(variant, "task_arity")) argc = 1;
    else if (!strcmp(variant, "task_instance")) inst = 1;
    else if (!strcmp(variant, "task_field")) field = 1;
    else if (!strcmp(variant, "task_watch")) tag = 0x4a;
    else if (!strcmp(variant, "task_cell")) {
      tag = 0x4b;
      inst = 9;
    } else if (strcmp(variant, "task_valid")) return 2;
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, tag, inst, field, argc);
    if (argc == 2) PUT(core, cl, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x04, 0, 0, 0, 0, 0, 0, 0, 1, 0);
  } else if (!strcmp(variant, "fold_field")) {
    /* OP_FOLD_FAMILY on Ordering (family 5) with non-canonical field=1. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, 0x1e, 0, 5, 1, 5,
        0x04, 0,0,0,0,0,0,0,0, 0x04, 0,0,0,0,0,0,0,1, 0x04, 0,0,0,0,0,0,0,2,
        0x0a, 0, 0, 0, 0, 0x0a, 0x13, 0, 9, 0, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0, 0, 0, 0);
  } else if (!strcmp(variant, "elim_arity")) {
    /* OP_ELIM on Result (family 12, 2 ctors) with inst=1, argc=3. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, 0x18, 1, 1, 0, 12, 3,
        0x06, 0, 0x0a, 0, 0, 0, 0,
        0x06, 0, 0x04, 0,0,0,0,0,0,0,0,
        0x0a, 0x13, 0, 19, 0, 3,
          0x0a, 0, 0, 0, 0, 0x0a, 7, 0, 13, 0, 0, 0x0a, 0x13, 0, 20, 0, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0, 0, 0, 0);
  } else if (!strcmp(variant, "elim_zero")) {
    /* OP_ELIM with field=0 (Unit/Sum only) and inst=3, argc=5. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, 0x18, 3, 0, 5,
        0x06, 0, 0x0a, 0, 0, 0, 0,
        0x04, 0,0,0,0,0,0,0,0, 0x04, 0,0,0,0,0,0,0,0, 0x04, 0,0,0,0,0,0,0,0,
        0x0a, 0x08, 0, 0, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0, 0, 0, 0);
  } else if (!strcmp(variant, "legacy_append")) {
    /* Simulates an S3 format-1 binding named `append` (same Core as `def seed := 1`). */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0, 0, 0, 0, 0x04, 0,0,0,0,0,0,0,1, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0, 0, 0, 0);
  } else if (!strcmp(variant, "legacy_agent")) {
    /* Simulates an S3 format-1 cell named `Agent := mkA`. */
    PUT(labels, ll, 0, 3, 'm', 'k', 'A');
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 0, 0, 0, 0);
  } else if (!strcmp(variant, "prog_ctor_arity")) {
    /* Two-node DB: node 1 is `cell Choice := yes`, node 2 has wrong-arity OP_CTOR on Choice.yes. */
    Byte c1[64], l1[16], t1[2] = {1, 0};
    size_t c1l = 0, l1l = 0;
    PUT(l1, l1l, 0, 3, 'y', 'e', 's');
    PUT(c1, c1l, 1, 2, 0, 1, 1);
    PUT(c1, c1l, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(c1, c1l, 0, 0, 0, 0, 0);
    Store s = {0};
    s.op = "craft";
    s.subject = path;
    arena_init(&s.arena, (size_t)1 << 24);
    Blob bc1 = {c1, c1l}, bt1 = {t1, sizeof t1}, bl1 = {l1, l1l}, g = {NULL, 0};
    Key k1, tag1, k2, tag2;
    PUT(labels, ll, 0);
    int ok = db_open(&s, path, 1, 1) && hash_def(bc1, bt1, &k1) &&
             name_tag(&s, 1, "Choice", &k1, bl1, g, &tag1);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, 0x13, 2, 0);
    memcpy(core + cl, k1.bytes, sizeof k1.bytes);
    cl += sizeof k1.bytes;
    PUT(core, cl, 1, 0, 1, 0x04, 0,0,0,0,0,0,0,0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0, 0, 0, 0);
    Blob bc2 = {core, cl}, bt2 = {type, tl}, bl2 = {labels, ll};
    if (ok) ok = hash_def(bc2, bt2, &k2) && name_tag(&s, 2, "Bad", &k2, bl2, g, &tag2);
    if (ok) {
      sqlite3_stmt *st = sql_prepare(&s, "INSERT INTO def(key,core,type) VALUES(?1,?2,?3)");
      int rc = st ? bind_key(st, 1, &k1) : SQLITE_ERROR;
      if (rc == SQLITE_OK) rc = bind_blob(st, 2, bc1);
      if (rc == SQLITE_OK) rc = bind_blob(st, 3, bt1);
      if (rc == SQLITE_OK) rc = sqlite3_step(st);
      ok = st && sql_done(&s, st, rc, "craft def 1");
    }
    if (ok) {
      sqlite3_stmt *st = sql_prepare(&s, "INSERT INTO def(key,core,type) VALUES(?1,?2,?3)");
      int rc = st ? bind_key(st, 1, &k2) : SQLITE_ERROR;
      if (rc == SQLITE_OK) rc = bind_blob(st, 2, bc2);
      if (rc == SQLITE_OK) rc = bind_blob(st, 3, bt2);
      if (rc == SQLITE_OK) rc = sqlite3_step(st);
      ok = st && sql_done(&s, st, rc, "craft def 2");
    }
    if (ok) {
      sqlite3_stmt *st = sql_prepare(&s,
        "INSERT INTO name(id,namespace,name,key,labels,guards,tag) VALUES(1,'program','Choice',?1,?2,?3,?4)");
      int rc = st ? bind_key(st, 1, &k1) : SQLITE_ERROR;
      if (rc == SQLITE_OK) rc = bind_blob(st, 2, bl1);
      if (rc == SQLITE_OK) rc = bind_blob(st, 3, g);
      if (rc == SQLITE_OK) rc = bind_key(st, 4, &tag1);
      if (rc == SQLITE_OK) rc = sqlite3_step(st);
      ok = st && sql_done(&s, st, rc, "craft name 1");
    }
    if (ok) {
      sqlite3_stmt *st = sql_prepare(&s,
        "INSERT INTO name(id,namespace,name,key,labels,guards,tag) VALUES(2,'program','Bad',?1,?2,?3,?4)");
      int rc = st ? bind_key(st, 1, &k2) : SQLITE_ERROR;
      if (rc == SQLITE_OK) rc = bind_blob(st, 2, bl2);
      if (rc == SQLITE_OK) rc = bind_blob(st, 3, g);
      if (rc == SQLITE_OK) rc = bind_key(st, 4, &tag2);
      if (rc == SQLITE_OK) rc = sqlite3_step(st);
      ok = st && sql_done(&s, st, rc, "craft name 2");
    }
    if (ok) ok = sql_exec(&s, "INSERT INTO link(owner,ord,target,in_type) VALUES(2,0,1,0)", "craft link");
    if (ok) ok = seal_snapshot(&s) && advance_revision(&s) && sql_exec(&s, "COMMIT", "commit craft");
    int closed = db_close(&s);
    arena_release(&s.arena);
    return (ok && closed) ? 0 : 1;
  } else if (!strcmp(variant, "local_fam_arity")) {
    /* Local tag==1 OP_FAMILY with wrong arity (1 arg for 0-param family) in a field. */
    PUT(labels, ll, 0, 1, 'C', 1, 'x');
    PUT(core, cl, 1, 2, 0, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 0);
    PUT(core, cl, 0, 1);
    PUT(core, cl, 0x0a, 0x07, 1, 0, 0, 1, 0x04, 0,0,0,0,0,0,0,0,
        1, 0, 0, 0, 0, 0, 1, 0, 0, 0);
  } else if (!strcmp(variant, "local_ann_arity")) {
    /* Local tag==1 OP_FAMILY with wrong arity inside a cocell-shaped def annotation. */
    PUT(labels, ll, 0, 1, 'c', 0);
    PUT(core, cl, 1, 3, 1, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 1);
    PUT(core, cl, 0, 0, 0, 0);
    PUT(core, cl, 0, 0x0a, 0x07, 1, 0, 0, 1, 0x04, 0,0,0,0,0,0,0,0,
        0x04, 0,0,0,0,0,0,0,0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0x07, 1, 0, 0, 1, 0x04, 0,0,0,0,0,0,0,0);
  } else if (!strcmp(variant, "result_arity")) {
    PUT(labels, ll, 0);
    /* Result as a nullary type, omitting A and E. */
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 7, 0, 12, 0, 0, 0x13, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 7, 0, 12, 0, 0);
  } else if (!strcmp(variant, "agent_arity") || !strcmp(variant, "limits_arity")) {
    int agent = !strcmp(variant, "agent_arity");
    Byte family = agent ? 15 : 8, ctor = agent ? 28 : 14;
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 7, 0, family, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 7, 0, family, 0, 0);
    PUT(core, cl, 0x0a, 0x13, 0, ctor, 0, 0, 0);
  } else if (!strcmp(variant, "ends")) {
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
  } else if (!strcmp(variant, "self_ref_unit")) {
    /* Single Unit def referencing itself via local tag=1 off=0. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 2, 0, 0, 0, 0x02, 1, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 2, 0, 0, 0);
  } else if (!strcmp(variant, "self_ref_task")) {
    /* Single Task Nat def referencing itself via local tag=1 off=0. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0, 0x02, 1, 0, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0);
  } else if (!strcmp(variant, "cocell_fwd_ref")) {
    /* Cocell with 2 defs where def 0 references local def 1 (forward ref). */
    PUT(labels, ll, 0, 1, 'c', 1, 'a', 1, 'b');
    PUT(core, cl, 1, 3, 2, 1, 1);
    PUT(core, cl, 0, 0, 1, 0, 0,0,0,0,0,0,0,0, 0, 1, 1);
    PUT(core, cl, 0, 0, 0, 0);
    PUT(core, cl, 0, 0x0a, 2, 0, 0, 0, 0x02, 1, 1);
    PUT(core, cl, 0, 0x0a, 2, 0, 0, 0, 0x0a, 8, 0, 0, 0, 0);
    type[1] = 2;
    PUT(type, tl, 0x0a, 2, 0, 0, 0, 0x0a, 2, 0, 0, 0);
  } else if (!strcmp(variant, "budget_bad_ver") || !strcmp(variant, "budget_overlong") ||
             !strcmp(variant, "budget_bad_writes") || !strcmp(variant, "budget_bad_scalar") ||
             !strcmp(variant, "budget_missing") || !strcmp(variant, "budget_forged")) {
    /* Valid `def Bad : Task Nat := done 1` with malformed, missing, or forged budget evidence. */
    PUT(labels, ll, 0);
    PUT(core, cl, 1, 1, 1, 0, 0, 0, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0);
    PUT(core, cl, 0x0a, 0x46, 0, 0, 2, 0x0a, 0, 0, 0, 0, 0x04, 0,0,0,0,0,0,0,1, 0);
    type[1] = 1;
    PUT(type, tl, 0x0a, 0x45, 0, 0, 1, 0x0a, 0, 0, 0, 0);
    if (!strcmp(variant, "budget_bad_ver")) {
      has_budget = 1;
      PUT(budget, bl, 0x54, 2, 0);
    } else if (!strcmp(variant, "budget_overlong")) {
      has_budget = 1;
      PUT(budget, bl, 0x54, 1, 0x80, 0x00);
    } else if (!strcmp(variant, "budget_bad_writes")) {
      has_budget = 1;
      PUT(budget, bl, 0x54, 1, 0, 0xa2, 0x9c, 0x01, 0, 0, 0, 0, 0, 2);
    } else if (!strcmp(variant, "budget_bad_scalar")) {
      has_budget = 1;
      PUT(budget, bl, 0x01, 0x00);
    } else if (!strcmp(variant, "budget_forged")) {
      /* Well-formed Task budget claiming W=1ms instead of 20002ms. */
      has_budget = 1;
      PUT(budget, bl, 0x54, 1, 0, 1, 0, 0, 0, 0, 0, 0);
    }
  } else {
    return 2;
  }
#undef PUT
  const char *binding = !strcmp(variant, "legacy_append") ? "append" :
                        !strcmp(variant, "legacy_agent") ? "Agent" : "Bad";
  Store s = {0};
  s.op = "craft";
  s.subject = path;
  arena_init(&s.arena, (size_t)1 << 24);
  Blob c = {core, cl}, t = {type, tl}, l = {labels, ll}, g = {NULL, 0};
  Key key, tag;
  int ok = db_open(&s, path, 1, 1) && hash_def(c, t, &key) &&
           name_tag(&s, 1, binding, &key, l, g, &tag);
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
      "INSERT INTO name(id,namespace,name,key,labels,guards,tag) VALUES(1,'program',?5,?1,?2,?3,?4)");
    int rc = st ? bind_key(st, 1, &key) : SQLITE_ERROR;
    if (rc == SQLITE_OK) rc = bind_blob(st, 2, l);
    if (rc == SQLITE_OK) rc = bind_blob(st, 3, g);
    if (rc == SQLITE_OK) rc = bind_key(st, 4, &tag);
    if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 5, binding, -1, SQLITE_STATIC);
    if (rc == SQLITE_OK) rc = sqlite3_step(st);
    ok = st && sql_done(&s, st, rc, "craft name");
  }
  if (ok && has_budget) {
    Blob bb = {budget, bl};
    sqlite3_stmt *st = sql_prepare(&s, "INSERT INTO obligation(owner,kind,evidence) VALUES(?1,'budget',?2)");
    int rc = st ? bind_key(st, 1, &key) : SQLITE_ERROR;
    if (rc == SQLITE_OK) rc = bind_blob(st, 2, bb);
    if (rc == SQLITE_OK) rc = sqlite3_step(st);
    ok = st && sql_done(&s, st, rc, "craft budget");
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
