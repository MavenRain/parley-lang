/* Named graph queries, adapted from errand-lang src/db/query.c and store.h.
   Query live occurrence bindings so a coalesced hash cannot conflate aliases. */
#include "db/internal.h"

#define DIRECT_SQL \
  "SELECT DISTINCT n.name,n.key FROM link l JOIN name n ON n.id=l."
static const char *const refs_sql = DIRECT_SQL "target WHERE l.owner=?1 ORDER BY 1";
static const char *const callers_sql = DIRECT_SQL "owner WHERE l.target=?1 ORDER BY 1";
static const char *const dependents_sql =
  "WITH RECURSIVE dep(id) AS (SELECT owner FROM link WHERE target=?1"
  " UNION SELECT l.owner FROM link l JOIN dep ON l.target=dep.id)"
  " SELECT n.name,n.key FROM name n JOIN dep ON n.id=dep.id ORDER BY n.name";

static void row(FILE *out, const char *name, const Key *key, const char *type) {
  fputs("{\"name\":", out);
  db_json(out, name);
  fputs(",\"key\":\"", out);
  db_hex(out, key);
  fputc('"', out);
  if (type) {
    fputs(",\"type\":", out);
    db_json(out, type);
  }
  fputs("}\n", out);
}

static int query_edges(Store *s, const char *verb, Node *n) {
  const char *sql = !strcmp(verb, "refs") ? refs_sql :
                    !strcmp(verb, "callers") ? callers_sql : dependents_sql;
  sqlite3_stmt *st = sql_prepare(s, sql);
  if (!st) return 0;
  int rc = sqlite3_bind_int64(st, 1, n->id);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  while (rc == SQLITE_ROW) {
    const char *name = (const char *)sqlite3_column_text(st, 0);
    Key k;
    if (!name || !get_key(st, 1, &k)) {
      db_error(s, "DB_CORRUPT", "missing graph edge");
      break;
    }
    row(s->out, name, &k, NULL);
    rc = sqlite3_step(st);
  }
  return sql_done(s, st, rc, "read edges");
}

static const Value *signature(Store *s, const char *arg) {
  size_t len = strlen(arg);
  if (!len || len > SOURCE_MAX_BYTES) {
    db_error(s, "DB_SIGNATURE", "signature length");
    return NULL;
  }
  char *expr = db_alloc(s, len + 40);
  if (!expr) return NULL;
  snprintf(expr, len + 40, "def dbSignature : %s\n := unit", arg);
  DeclList ds = {0};
  TokenList ts;
  if (!lex_source(&s->arena, "find", expr, strlen(expr), &ts, &s->diag) ||
      !parse_source(&s->arena, "find", ORIGIN_PROGRAM, &ts, &ds, &s->diag)) return NULL;
  if (ds.count != 1 || !ds.items[0].type) {
    db_error(s, "DB_SIGNATURE", "expected exactly one signature");
    return NULL;
  }
  return check_signature(&s->m, &ds);
}

/* A cell stores its resolved telescope on the family. A cocell
   elaborates to a group with a definition for its public constructor
   of types. The position family in that group is private. */
static const Value *binding_type(Store *s, const Node *n) {
  Machine *m = &s->m;
  m->def = n->name;
  m->fuel = EVAL_FUEL_STEPS;
  if (n->kind == 2) {
    const FamilyInfo *f = &m->families[n->start.family];
    uint32_t length = f->param_count + f->index_count;
    if (length >= EVAL_DEPTH_LIMIT) {
      db_error(s, "DB_LIMIT", "family signature exceeds the depth limit");
      return NULL;
    }
    Core *t = db_alloc(s, (length + 1u) * sizeof *t);
    if (!t) return NULL;
    t[length].kind = CORE_UNIV;
    t[length].nat = f->universe;
    for (uint32_t i = length; i-- > 0;) {
      t[i].kind = CORE_PI;
      t[i].a = i < f->param_count ? f->param_types[i] : f->index_types[i - f->param_count];
      t[i].b = &t[i + 1];
      t[i].name = pi_name(t[i].b);
    }
    return eval_core(m, NULL, t);
  }
  for (uint32_t i = 0; i < n->size.def; ++i) {
    const DefInfo *d = &m->defs[n->start.def + i];
    if (!strcmp(d->name, n->name)) return d->type;
  }
  db_error(s, "DB_CORRUPT", "binding has no public definition");
  return NULL;
}

static int find_type(Store *s, const char *arg) {
  const Value *type = signature(s, arg);
  if (!type || s->diag.set) return 0;
  sqlite3_stmt *st = sql_prepare(s, "SELECT id FROM name ORDER BY name");
  if (!st) return 0;
  int rc;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    sqlite3_int64 id = sqlite3_column_int64(st, 0);
    if (id < 1 || id > s->count) {
      db_error(s, "DB_CORRUPT", "invalid name id");
      break;
    }
    Node *n = &s->nodes[id - 1];
    const Value *candidate = binding_type(s, n);
    if (!candidate) break;
    if (conv_values(&s->m, 0, type, candidate)) row(s->out, n->name, &n->key, NULL);
    if (s->diag.set) break;
  }
  return sql_done(s, st, rc, "signature query");
}

int db_query(Store *s, const char *verb, const char *arg) {
  if (!read_graph(s, "database", "", 0)) return 0;
  s->subject = arg;
  if (!strcmp(verb, "find")) return find_type(s, arg);
  Node *n = NULL;
  for (uint32_t i = 0; i < s->count; ++i)
    if (!strcmp(s->nodes[i].name, arg)) n = &s->nodes[i];
  if (!n) return db_error(s, "DB_MISSING", "unknown name");
  if (strcmp(verb, "type")) return query_edges(s, verb, n);
  const Value *type = binding_type(s, n);
  if (!type) return 0;
  size_t cap = 65536u;
  char *buf = NULL;
  int unprintable = 0;
  for (;;) {
    buf = db_alloc(s, cap);
    if (!buf) return 0;
    s->m.fuel = EVAL_FUEL_STEPS;
    unprintable = 0;
    if (value_print_kind(&s->m, NULL, 0, type, buf, cap, &unprintable)) break;
    if (s->diag.set) return 0;
    if (unprintable)
      return db_error(s, "DB_ENCODING", "signature cannot be printed in surface syntax");
    if (cap >= (1u << 20))
      return db_error(s, "DB_LIMIT", "signature exceeds printer limit");
    cap <<= 1;
  }
  row(s->out, n->name, &n->key, buf);
  return 1;
}

/* Only indexed metadata lookups and the embedded domain. No graph walk. */
int rename_binding(Store *s, const char *old, const char *name) {
  s->subject = name;
  if (!front_load(&s->arena, "rename", "", 0, &s->decls, &s->diag) ||
      !check_program(&s->arena, &s->decls, &s->m, &s->diag)) return 0;
  if (!check_db_name(&s->m, name)) return db_error(s, "DB_NAME", "invalid or reserved name");
  sqlite3_stmt *st = sql_prepare(s,
    "SELECT 1 FROM name WHERE namespace='program' AND name=?1"
    " UNION ALL SELECT 1 FROM member WHERE symbol=?1 LIMIT 1");
  if (!st) return 0;
  int rc = sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (!sql_done(s, st, rc, "look up new name")) return 0;
  if (rc == SQLITE_ROW) return db_error(s, "DB_NAME", "name already in use");
  s->subject = old;
  st = sql_prepare(s, "SELECT id,tag,key,labels,core,type,guards FROM name LEFT JOIN def USING(key)"
                      " WHERE namespace='program' AND name=?1");
  if (!st) return 0;
  rc = sqlite3_bind_text(st, 1, old, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  Key stored, tag, key, actual;
  sqlite3_int64 id = rc == SQLITE_ROW ? sqlite3_column_int64(st, 0) : 0;
  Blob labels = {0}, core = {0}, type = {0}, guards = {0};
  if (rc == SQLITE_ROW) {
    labels = get_blob(s, st, 3);
    core = get_blob(s, st, 4);
    type = get_blob(s, st, 5);
    guards = get_blob(s, st, 6);
  }
  int valid = rc == SQLITE_ROW && get_key(st, 1, &stored) &&
              get_key(st, 2, &key) && !s->diag.set &&
              name_tag(s, id, old, &key, labels, guards, &tag) && same_key(&tag, &stored) &&
              hash_def(core, type, &actual) && same_key(&key, &actual);
  if (!sql_done(s, st, rc, "look up old name")) return 0;
  if (rc == SQLITE_DONE) return db_error(s, "DB_MISSING", "unknown name");
  if (!valid) return db_error(s, "DB_CORRUPT", "invalid name checksum");
  if (!name_tag(s, id, name, &key, labels, guards, &tag)) return 0;
  st = sql_prepare(s, "UPDATE name SET name=?1,tag=?3 WHERE namespace='program' AND name=?2");
  if (!st) return 0;
  rc = sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 2, old, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = bind_key(st, 3, &tag);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (!sql_done(s, st, rc, "rename binding")) return 0;
  if (sqlite3_changes(s->db) != 1) return db_error(s, "DB_MISSING", "unknown name");
  return advance_revision(s);
}
