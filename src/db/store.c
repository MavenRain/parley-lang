/* The publication pass. Adapted from errand-lang src/db/store.c.
   A single SQLite transaction also encloses snapshot loading and replay. */
#include "db/internal.h"

static int finish(Store *s, sqlite3_stmt *st, int rc, const char *op) {
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  return sql_done(s, st, rc, op);
}

static int same_column(sqlite3_stmt *st, int i, Blob b) {
  if (sqlite3_column_type(st, i) != SQLITE_BLOB) return 0;
  const void *data = sqlite3_column_blob(st, i);
  int n = sqlite3_column_bytes(st, i);
  return n == (int)b.len && (!b.len || (data && !memcmp(b.data, data, b.len)));
}

int verify_budget_row(Store *s, const Key *key, Blob expected) {
  sqlite3_stmt *st = sql_prepare(s, "SELECT evidence FROM obligation WHERE owner=?1 AND kind='budget'");
  if (!st) return 0;
  int rc = bind_key(st, 1, key);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (expected.len) {
    if (rc == SQLITE_DONE || (rc == SQLITE_ROW && !same_column(st, 0, expected)))
      db_error(s, "DB_CORRUPT", "stored budget evidence does not match");
  } else if (rc == SQLITE_ROW) {
    db_error(s, "DB_CORRUPT", "unexpected budget evidence row");
  }
  return sql_done(s, st, rc, "verify budget row");
}

/* Collision handling must compare the original row, including its type,
   before deciding whether an existing key is reusable. */
static int definition(Store *s, Node *n) {
  if (!db_test(s, "key", n)) return 0;
  sqlite3_stmt *st = sql_prepare(s, "SELECT core,type FROM def WHERE key=?1");
  if (!st) return 0;
  int rc = bind_key(st, 1, &n->key);
  if (rc == SQLITE_OK) rc = sqlite3_step(st);
  if (rc == SQLITE_ROW) {
    if (!same_column(st, 0, n->core) || !same_column(st, 1, n->type))
      db_error(s, "DB_COLLISION", "different canonical bytes at a definition key");
    else ++s->reused;
  }
  if (!sql_done(s, st, rc, "compare key")) return 0;
  if (rc == SQLITE_ROW) return 1;
  st = sql_prepare(s, "INSERT INTO def(key,core,type) VALUES(?1,?2,?3)");
  if (!st) return 0;
  rc = bind_key(st, 1, &n->key);
  if (rc == SQLITE_OK) rc = bind_blob(st, 2, n->core);
  if (rc == SQLITE_OK) rc = bind_blob(st, 3, n->type);
  n->inserted = 1;
  return finish(s, st, rc, "insert checked definition");
}

static int obligation(Store *s, Node *n, const char *kind, Blob b) {
  sqlite3_stmt *st = sql_prepare(s, "INSERT INTO obligation VALUES(?1,?2,?3)");
  if (!st) return 0;
  int rc = bind_key(st, 1, &n->key);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 2, kind, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = bind_blob(st, 3, b);
  return finish(s, st, rc, "record obligation");
}

static int edge(Store *s, Node *n, Node *target, const char *kind) {
  sqlite3_stmt *st = sql_prepare(s, "INSERT INTO dep VALUES(?1,?2,?3)"
                                   " ON CONFLICT(src,dst,kind) DO NOTHING");
  if (!st) return 0;
  int rc = bind_key(st, 1, &n->key);
  if (rc == SQLITE_OK) rc = bind_key(st, 2, &target->key);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 3, kind, -1, SQLITE_STATIC);
  return finish(s, st, rc, "record dependency");
}

static int evidence(Store *s, Node *n) {
  int conversion = 0;
  for (Link *l = n->links; l; l = l->next) {
    if (!edge(s, n, l->target, "explicit")) return 0;
    if (l->role & ~USE_REFERENCE) {
      conversion = 1;
      if (!edge(s, n, l->target, "conversion")) return 0;
    }
  }
  if (n->law) {
    sqlite3_stmt *st = sql_prepare(s, "INSERT INTO law VALUES(?1,?2,?3)");
    if (!st) return 0;
    int rc = bind_key(st, 1, &n->key);
    if (rc == SQLITE_OK) rc = bind_blob(st, 2, n->type);
    if (rc == SQLITE_OK) rc = bind_blob(st, 3, n->core);
    if (!finish(s, st, rc, "record law")) return 0;
  }
  if (conversion) {
    if (!obligation(s, n, "conversion", n->conversion)) return 0;
  }
  if (n->contract && !obligation(s, n, "contract", n->type)) return 0;
  return !n->budget.len || obligation(s, n, "budget", n->budget);
}

static int clear_rows(Store *s, Node *n, const char *sql) {
  sqlite3_stmt *st = sql_prepare(s, sql);
  return st && finish(s, st, sqlite3_bind_int64(st, 1, n->id), "replace binding");
}

static int member(Store *s, Node *n, const char *symbol) {
  if (!symbol || !strcmp(n->name, symbol)) return 1;
  sqlite3_stmt *st = sql_prepare(s, "INSERT INTO member VALUES(?1,?2)"
                                   " ON CONFLICT(symbol,owner) DO NOTHING");
  if (!st) return 0;
  int rc = sqlite3_bind_text(st, 1, symbol, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(st, 2, n->id);
  return finish(s, st, rc, "record member");
}

static int binding(Store *s, Node *n) {
  Key tag;
  /* A key hit can reuse the proof but the normal forms can name
     different live family slots. Record those in the binding. */
  s->m.fuel = EVAL_FUEL_STEPS;
  if (!conversion_bytes(s, n, n->links, &n->conversion, &n->guard_slots) ||
      !name_tag(s, n->id, n->name, &n->key, n->labels, n->guard_slots, &tag)) return 0;
  sqlite3_stmt *st = sql_prepare(s,
    "INSERT INTO name(id,namespace,name,key,labels,tag,guards) VALUES(?1,'program',?2,?3,?4,?5,?6)"
    " ON CONFLICT(id) DO UPDATE SET key=excluded.key,labels=excluded.labels,"
    " tag=excluded.tag,guards=excluded.guards");
  if (!st) return 0;
  int rc = sqlite3_bind_int64(st, 1, n->id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_text(st, 2, n->name, -1, SQLITE_STATIC);
  if (rc == SQLITE_OK) rc = bind_key(st, 3, &n->key);
  if (rc == SQLITE_OK) rc = bind_blob(st, 4, n->labels);
  if (rc == SQLITE_OK) rc = bind_key(st, 5, &tag);
  if (rc == SQLITE_OK) rc = bind_blob(st, 6, n->guard_slots);
  if (!finish(s, st, rc, "bind name") ||
      !clear_rows(s, n, "DELETE FROM link WHERE owner=?1") ||
      !clear_rows(s, n, "DELETE FROM member WHERE owner=?1")) return 0;
  Machine *m = &s->m;
  for (uint32_t i = 0; i < n->size.def; ++i)
    if (!member(s, n, m->defs[n->start.def + i].name)) return 0;
  for (uint32_t i = 0; i < n->size.family; ++i)
    if (!member(s, n, m->families[n->start.family + i].name)) return 0;
  for (uint32_t i = 0; i < n->size.ctor; ++i) {
    CtorInfo *t = &m->ctors[n->start.ctor + i];
    if (!member(s, n, t->name)) return 0;
    for (uint32_t j = 0; j < t->field_count; ++j)
      if (!member(s, n, t->fields[j].name)) return 0;
  }
  return 1;
}

static int occurrences(Store *s, Node *n) {
  sqlite3_int64 ord = 0;
  for (Link *l = n->links; l; l = l->next) {
    sqlite3_stmt *st = sql_prepare(s, "INSERT INTO link VALUES(?1,?2,?3,?4)");
    if (!st) return 0;
    int rc = sqlite3_bind_int64(st, 1, n->id);
    if (rc == SQLITE_OK) rc = sqlite3_bind_int64(st, 2, ord++);
    if (rc == SQLITE_OK) rc = sqlite3_bind_int64(st, 3, l->target->id);
    if (rc == SQLITE_OK) rc = sqlite3_bind_int(st, 4, l->in_type);
    if (!finish(s, st, rc, "record occurrence")) return 0;
  }
  return 1;
}

/* A pending dependent may be invisible during admission of an earlier
   replacement. Once all slots are known, enforce freshness across the
   entire live namespace, including fields and generated definitions. */
static int distinct_symbols(Store *s) {
  sqlite3_stmt *st = sql_prepare(s,
    "SELECT symbol FROM member JOIN name ON namespace='program' AND name=symbol"
    " UNION ALL SELECT symbol FROM member GROUP BY symbol HAVING count(*)>1 LIMIT 1");
  if (!st) return 0;
  int rc = sqlite3_step(st);
  if (rc == SQLITE_ROW) {
    const char *symbol = (const char *)sqlite3_column_text(st, 0);
    if (symbol) diag_fail(&s->diag, "REFUSE_NAME", symbol, "%s is already defined", symbol);
    else db_error(s, "DB_CORRUPT", "invalid member name");
  }
  return sql_done(s, st, rc, "verify binding names");
}

int write_graph(Store *s) {
  /* Bind all names before inserting their links. New sources may refer
     to earlier submissions with higher slot numbers. */
  for (uint32_t i = 0; i < s->count; ++i) {
    Node *n = &s->nodes[i];
    if (!n->submitted && !n->changed) continue;
    s->subject = n->name;
    if (!definition(s, n) || !binding(s, n)) return 0;
  }
  for (uint32_t i = 0; i < s->count; ++i) {
    Node *n = &s->nodes[i];
    if (!n->submitted && !n->changed) {
      if (n->replay) {
        s->subject = n->name;
        if (!verify_budget_row(s, &n->key, n->budget)) return 0;
      }
      continue;
    }
    s->subject = n->name;
    if ((n->inserted ? !evidence(s, n) :
         ((n->submitted || n->replay) && !verify_budget_row(s, &n->key, n->budget))) ||
        !occurrences(s, n)) return 0;
  }
  s->subject = "publish";
  return distinct_symbols(s) && seal_snapshot(s) &&
         db_test(s, "publish", NULL) && advance_revision(s);
}
