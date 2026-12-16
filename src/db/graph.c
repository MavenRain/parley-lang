/* Reconstruct the live graph in dependency order. Only submitted
   declarations enter check_at. The snapshot stays open through commit. */
#include "db/internal.h"

static int damaged(Store *s, const char *what) {
  return db_error(s, "DB_CORRUPT", what);
}

static Node *by_id(Store *s, sqlite3_int64 id) {
  return id > 0 && id <= s->count ? &s->nodes[id - 1] : NULL;
}

static Node *by_name(Store *s, const char *name) {
  for (uint32_t i = 0; i < s->count; ++i)
    if (!strcmp(s->nodes[i].name, name)) return &s->nodes[i];
  return NULL;
}

static int read_nodes(Store *s, Counts *size) {
  sqlite3_stmt *st = sql_prepare(s, "SELECT count(*) FROM name");
  if (!st) return 0;
  int rc = sqlite3_step(st);
  sqlite3_int64 total = rc == SQLITE_ROW ? sqlite3_column_int64(st, 0) : -1;
  if (!sql_done(s, st, rc, "count bindings")) return 0;
  uint32_t limit = db_count_limit();
  if (total < 0 || total > limit)
    return db_error(s, "DB_LIMIT", "too many bindings");
  /* The declaration list includes the domain and replacements. Reserve
     room only up to the limit. Charge a new slot when it is used. */
  s->cap = s->decls.count > limit - (size_t)total ? limit : (uint32_t)(total + s->decls.count);
  s->nodes = db_alloc(s, sizeof *s->nodes * s->cap);
  if (!s->nodes) return 0;
  st = sql_prepare(s, "SELECT n.id,n.name,n.key,n.labels,d.core,d.type,n.tag,n.guards"
                      " FROM name n LEFT JOIN def d ON d.key=n.key"
                      " WHERE n.namespace='program' ORDER BY n.id");
  if (!st) return 0;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    const char *name = (const char *)sqlite3_column_text(st, 1);
    int length = sqlite3_column_bytes(st, 1);
    if (sqlite3_column_int64(st, 0) != s->count + 1 || s->count >= total ||
        !name || length <= 0 || length >= (int)sizeof s->diag.def ||
        (int)strlen(name) != length) {
      damaged(s, "invalid binding");
      break;
    }
    Node *n = &s->nodes[s->count++];
    n->id = s->count;
    n->saved = 1;
    s->subject = n->name = arena_strndup(&s->arena, name, (size_t)length);
    Key tag, stored;
    n->labels = get_blob(s, st, 3);
    n->guard_slots = get_blob(s, st, 7);
    if (!n->name || !get_key(st, 2, &n->old_key) ||
        !get_key(st, 6, &stored) || s->diag.set ||
        !name_tag(s, n->id, n->name, &n->old_key, n->labels, n->guard_slots, &tag) ||
        !same_key(&stored, &tag)) {
      damaged(s, "invalid name or key");
      break;
    }
    n->old_core = get_blob(s, st, 4);
    n->old_type = get_blob(s, st, 5);
    Key actual;
    if (s->diag.set || !hash_def(n->old_core, n->old_type, &actual) ||
        !same_key(&actual, &n->old_key) || !node_sizes(s, n)) {
      damaged(s, "canonical bytes do not match the stored key");
      break;
    }
    size->def += n->size.def;
    size->family += n->size.family;
    size->ctor += n->size.ctor;
    if (size->def > limit || size->family > limit || size->ctor > limit) {
      db_error(s, "DB_LIMIT", "stored declaration limit");
      break;
    }
  }
  if (!sql_done(s, st, rc, "read bindings")) return 0;
  if (s->count != total) return damaged(s, "missing binding");
  s->subject = "link";
  st = sql_prepare(s, "SELECT owner,ord,target,in_type FROM link ORDER BY owner,ord");
  if (!st) return 0;
  Link **end = NULL;
  Node *last = NULL;
  sqlite3_int64 ord = 0;
  while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
    Node *n = by_id(s, sqlite3_column_int64(st, 0));
    Node *target = by_id(s, sqlite3_column_int64(st, 2));
    if (!n || !target || n == target) {
      damaged(s, "bad occurrence binding");
      break;
    }
    if (last != n) {
      end = &n->old_links;
      last = n;
      ord = 0;
    }
    if (sqlite3_column_int64(st, 1) != ord++) {
      damaged(s, "missing reference");
      break;
    }
    Link *l = db_alloc(s, sizeof *l);
    if (!l) break;
    l->target = target;
    l->in_type = sqlite3_column_int(st, 3);
    *end = l;
    end = &l->next;
  }
  return sql_done(s, st, rc, "read links");
}

static size_t span(const Decl *d) {
  return d->kind == DECL_FAMILY && d->block_count > 1 ? d->block_count : 1;
}

static int prepare(Store *s, const char *source, const char *text, size_t len) {
  Machine *m = &s->m;
  Counts size = {0};
  if (!front_load(&s->arena, source, text, len, &s->decls, &s->diag) ||
      !read_nodes(s, &size) ||
      !check_start(&s->arena, &s->decls, m, &s->diag, size.def, size.family, size.ctor)) return 0;
  s->def = db_alloc(s, sizeof *s->def * m->def_cap);
  s->family = db_alloc(s, sizeof *s->family * m->family_cap);
  s->ctor = db_alloc(s, sizeof *s->ctor * m->ctor_cap);
  s->uses = db_alloc(s, m->def_cap);
  s->order = db_alloc(s, sizeof *s->order * m->def_cap);
  s->family_uses = db_alloc(s, m->family_cap);
  s->family_order = db_alloc(s, sizeof *s->family_order * m->family_cap);
  if (s->diag.set) return 0;
  m->read_order = s->order;
  m->family_read_order = s->family_order;
  while (s->first < s->decls.count && s->decls.items[s->first].origin == ORIGIN_DOMAIN) {
    if (!check_at(m, &s->decls, s->first)) return 0;
    s->first += span(&s->decls.items[s->first]);
  }
  s->check_fuel = m->fuel;
  s->domain = counts(m);
  for (size_t i = s->first; i < s->decls.count; i += span(&s->decls.items[i])) {
    const char *name = s->decls.items[i].name;
    s->subject = name;
    Node *n = by_name(s, name);
    if (n && n->submitted) return db_error(s, "REFUSE_NAME", "duplicate declaration");
    if (strlen(name) >= sizeof s->diag.def) return db_error(s, "DB_NAME", "name is too long");
    if (!n) {
      if (s->count == s->cap) return db_error(s, "DB_LIMIT", "too many bindings");
      n = &s->nodes[s->count++];
      n->id = s->count;
      n->name = name;
    }
    n->submitted = 1;
    ++s->submitted;
  }
  return 1;
}

/* A replacement does not cut the old reverse closure. Even a supplied
   intermediate with a new body still requires its old callers. */
static int require_repair(Store *s, Node *root) {
  root->repair = 1;
  int more;
  do {
    more = 0;
    for (uint32_t i = 0; i < s->count; ++i) {
      Node *n = &s->nodes[i];
      if (n->repair) continue;
      for (Link *l = n->old_links; l; l = l->next) {
        if (!l->target->repair) continue;
        n->repair = more = 1;
        if (!n->submitted)
          return diag_fail(&s->diag, "DB_REPAIR", n->name,
                           "changed type of %s requires %s in this batch", root->name, n->name);
        break;
      }
    }
  } while (more);
  return 1;
}

static void begin_node(Store *s, Node *n) {
  Machine *m = &s->m;
  n->start = counts(m);
  s->subject = m->def = n->name;
  m->fuel = EVAL_FUEL_STEPS;
  memset(s->uses, 0, m->def_cap);
  m->read_count = 0;
  memset(s->family_uses, 0, m->family_cap);
  m->family_read_count = 0;
}

/* Two separately declared cell families can share content. The kernel
   still distinguishes their slots in the current checked environment.
   Slot identity is live metadata and never part of the portable key. */
static int same_links(Link *a, Link *b, int type_only) {
  if (type_only) {
    while (a && !a->in_type) a = a->next;
    while (b && !b->in_type) b = b->next;
  }
  while (a && b) {
    if (a->target != b->target || a->in_type != b->in_type) return 0;
    a = a->next;
    b = b->next;
  }
  return !a && !b;
}

static int finish_node(Store *s, Node *n) {
  Machine *m = &s->m;
  uint32_t limit = db_count_limit();
  if (m->def_count - s->domain.def > limit ||
      m->family_count - s->domain.family > limit ||
      m->ctor_count - s->domain.ctor > limit)
    return db_error(s, "DB_LIMIT", "proposed graph exceeds the stored declaration limit");
  for (uint32_t i = n->start.def; i < m->def_count; ++i) s->def[i] = n;
  for (uint32_t i = n->start.family; i < m->family_count; ++i) s->family[i] = n;
  for (uint32_t i = n->start.ctor; i < m->ctor_count; ++i) s->ctor[i] = n;
  int check_all = !strcmp(s->op, "export") || !strcmp(s->op, "import");
  if ((n->submitted || n->replay || check_all) && !prove_node(s, n)) return 0;
  if (check_all && n->saved && !verify_budget_row(s, &n->old_key, n->budget)) return 0;
  if (!encode_node(s, n)) return 0;
  if (n->saved && !same_links(n->old_links, n->links, 0)) n->changed = 1;
  if (!n->submitted && !n->replay && (n->changed || !same_blob(n->core, n->old_core) ||
                                     !same_blob(n->type, n->old_type)))
    return damaged(s, "checked declaration failed to round trip");
  /* A cell declaration's entire constructor telescope is its interface. */
  if (n->saved && (!same_blob(n->type, n->old_type) || !same_links(n->old_links, n->links, 1) ||
                   (n->kind != 1 && (n->changed || n->replay))) &&
      !require_repair(s, n)) return 0;
  if (!n->submitted && n->changed) ++s->rehashed;
  n->ready = 1;
  return 1;
}

static int restore_ready(Store *s) {
  int more;
  do {
    more = 0;
    for (uint32_t i = 0; i < s->count; ++i) {
      Node *n = &s->nodes[i];
      if (n->submitted || n->ready) continue;
      Link *l = n->old_links;
      while (l && l->target->ready) l = l->next;
      if (l) continue;
      begin_node(s, n);
      if (!decode_node(s, n) || !finish_node(s, n)) return 0;
      more = 1;
    }
  } while (more);
  return 1;
}

int read_graph(Store *s, const char *source, const char *text, size_t len) {
  if (!check_snapshot(s) || !prepare(s, source, text, len) || !restore_ready(s)) return 0;
  Machine *m = &s->m;
  for (size_t i = s->first; i < s->decls.count; i += span(&s->decls.items[i])) {
    Decl *d = &s->decls.items[i];
    Node *n = by_name(s, d->name);
    if (!n) return damaged(s, "missing batch binding");
    begin_node(s, n);
    /* Reconstruction, quoting and the scalar verifier have independent
       limits. Keep one checker budget for the domain and whole batch. */
    m->fuel = s->check_fuel;
    m->reads = s->uses;
    m->family_reads = s->family_uses;
    int ok = check_at(m, &s->decls, i);
    s->check_fuel = m->fuel;
    m->reads = NULL;
    m->family_reads = NULL;
    if (!ok) {
      if (s->diag.set && !strcmp(s->diag.code, "NAME_UNKNOWN") &&
          !strncmp(s->diag.msg, "unknown name ", 13)) {
        const char *missing = s->diag.msg + 13;
        int cyclic = 0;
        for (uint32_t j = 0; j < s->count; ++j) {
          Node *wait = &s->nodes[j];
          if (!wait->ready && !wait->submitted && !strcmp(missing, wait->name)) {
            cyclic = 1;
            break;
          }
        }
        if (!cyclic) {
          sqlite3_stmt *st = NULL;
          if (sqlite3_prepare_v2(s->db, "SELECT owner FROM member WHERE symbol=?1", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_bind_text(st, 1, missing, -1, SQLITE_STATIC) == SQLITE_OK) {
              while (sqlite3_step(st) == SQLITE_ROW) {
                Node *wait = by_id(s, sqlite3_column_int64(st, 0));
                if (wait && !wait->ready && !wait->submitted) {
                  cyclic = 1;
                  break;
                }
              }
            }
            sqlite3_finalize(st);
          }
        }
        if (cyclic) s->diag.code = "DB_CYCLE";
      }
      return 0;
    }
    n->kind = d->kind == DECL_DEF ? 1 : d->kind == DECL_FAMILY ? 2 : 3;
    n->size.def = m->def_count - n->start.def;
    n->size.family = m->family_count - n->start.family;
    n->size.ctor = m->ctor_count - n->start.ctor;
    if (!finish_node(s, n) || !restore_ready(s)) return 0;
  }
  for (uint32_t i = 0; i < s->count; ++i)
    if (!s->nodes[i].ready) return damaged(s, "cyclic dependency in storage");
  if (s->submitted != m->checked_program) return damaged(s, "unexpected declaration check count");
  return !s->diag.set;
}
