/* Only the main thread can own a Store or call the pinned SQLite build. */
#ifndef PARLEY_STORAGE_INTERNAL_H
#define PARLEY_STORAGE_INTERNAL_H

#include "db/db.h"
#include "front/check.h"
#include "front/front.h"
#include "front/task.h"
#include "sqlite3.h"

#include <string.h>

#define DB_LIMIT 65536u
#define DB_BYTES (16u << 20)
#define DB_NS "program"

typedef unsigned char Byte;
typedef struct {
  const Byte *data;
  size_t len;
} Blob;
typedef struct {
  Byte bytes[DB_KEY_BYTES];
} Key;

typedef struct Node Node;
typedef struct Link Link;
struct Link {
  Link *next;
  Node *target;
  unsigned role;
  uint32_t def;
  int in_type;
};

typedef struct {
  uint32_t def, family, ctor;
} Counts;

/* Each slot represents one binding. Equal content may have several
   independently editable bindings. Links map reference occurrences to
   slots, never to display strings. Only keys enter canonical bytes. */
struct Node {
  sqlite3_int64 id;
  const char *name;
  Key old_key, key;
  Blob old_core, old_type, labels, guard_slots;
  Blob core, type, budget, conversion;
  const Core **prior_types;
  Counts start, size;
  Link *old_links, *links, *last;
  unsigned kind, replay;
  int saved, submitted, ready, changed, repair, law, contract, inserted;
};

typedef struct {
  Arena arena;
  Diag diag;
  Machine m;
  DeclList decls;
  sqlite3 *db;
  sqlite3_int64 revision;
  Key root;
  uint64_t check_fuel;
  int created;
  Node *nodes;
  Node **def, **family, **ctor;
  Counts domain;
  uint32_t count, cap;
  unsigned char *uses;
  uint32_t *order;
  unsigned char *family_uses;
  uint32_t *family_order;
  size_t first;
  uint32_t submitted, rehashed, reused, laws, budgets, conversions;
  const char *op;
  FILE *out;
  const char *subject;
} Store;

static inline int same_key(const Key *a, const Key *b) {
  return !memcmp(a->bytes, b->bytes, DB_KEY_BYTES);
}

static inline int same_blob(Blob a, Blob b) {
  return a.len == b.len && (!a.len || !memcmp(a.data, b.data, a.len));
}

static inline Counts counts(const Machine *m) {
  Counts c = {m->def_count, m->family_count, m->ctor_count};
  return c;
}

int db_error(Store *s, const char *code, const char *context);
typedef struct {
  const char *code, *detail, *hint;
} DbHelp;
const DbHelp *db_help(const char *code);
int sql_error(Store *s, int rc, const char *op);
int sql_exec(Store *s, const char *sql, const char *op);
sqlite3_stmt *sql_prepare(Store *s, const char *sql);
int sql_done(Store *s, sqlite3_stmt *st, int rc, const char *op);
int bind_blob(sqlite3_stmt *st, int i, Blob b);
int bind_key(sqlite3_stmt *st, int i, const Key *k);
int get_key(sqlite3_stmt *st, int i, Key *k);
Blob get_blob(Store *s, sqlite3_stmt *st, int i);
void *db_alloc(Store *s, size_t n);
void db_json(FILE *out, const char *str);
void db_hex(FILE *out, const Key *key);

int hash_def(Blob core, Blob type, Key *key);
const char *pi_name(const Core *body);
int node_sizes(Store *s, Node *n);
int encode_node(Store *s, Node *n);
int conversion_bytes(Store *s, Node *n, Link *links, Blob *bytes, Blob *slots);
int decode_node(Store *s, Node *n);
int encode_budget(Store *s, Node *n, const IrBudget *budget, uint32_t count);
int encode_task_budget(Store *s, Node *n, const TaskBudget *budget);
int valid_budget_blob(Blob b);
int verify_budget_row(Store *s, const Key *key, Blob expected);
int replay_precheck(Store *s, Node *n, int dialog);
int prove_node(Store *s, Node *n);
int read_graph(Store *s, const char *source, const char *text, size_t len);
int write_graph(Store *s);
int advance_revision(Store *s);
int name_tag(Store *s, sqlite3_int64 id, const char *name, const Key *key,
             Blob labels, Blob guards, Key *tag);
int read_state(Store *s);
int check_snapshot(Store *s);
int seal_snapshot(Store *s);
int rename_binding(Store *s, const char *old, const char *name);
int db_query(Store *s, const char *verb, const char *arg);
int snapshot(Store *s, const char *dest);
int db_open(Store *s, const char *path, int create, int write);
int db_close(Store *s);

#ifdef PARLEY_DB_TEST
uint32_t db_count_limit(void);
int db_test(Store *s, const char *event, Node *n);
#else
#define db_count_limit() DB_LIMIT
#define db_test(s, event, n) 1
#endif
#endif
