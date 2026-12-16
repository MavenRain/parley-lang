/* Deterministic, offline interpretation of checked Task values. No host
   processes, network, file handles or callbacks are held by a task. */
#include "front/mock.h"
#include "front/data.h"
#include "front/front.h"

#include <string.h>

#define WORLD_ROWS_MAX 8192u

typedef struct Job Job;
typedef struct Record Record;
struct Record {
  uint32_t offset;
  const Value *payload;
  int notice;
  Record *next;
};

typedef struct {
  uint32_t id, cleanup;
  const Value *agent, *prompt;
  Record *first, *last;
  int issued;
  Job *active;
} Occurrence;

typedef struct {
  Machine *m;
  const TaskBudget *budget;
  MockReport *report;
  Occurrence turns[TASK_PROMPTS_MAX];
  uint32_t count, jobs, seq;
  uint32_t held_events, held_bytes, held_replies;
  uint32_t input_ms;
  const Value *event, *result, *agent, *prompt;
} Runner;

static int invalid(Runner *r, const char *why) {
  return diag_fail(r->m->diag, "MOCK_WORLD", r->m->def, "%s", why);
}

static int exceeded(Runner *r, const char *why) {
  return diag_fail(r->m->diag, "TASK_BOUND", r->m->def, "%s", why);
}

static void *alloc(Runner *r, size_t bytes) {
  void *p = arena_alloc(r->m->arena, bytes);
  if (!p) diag_fail(r->m->diag, "OOM", r->m->def, "mock arena exhausted");
  return p;
}

static int natural(TextSpan s, uint32_t *out) {
  uint32_t x = 0;
  for (size_t i = 0; i < s.len; ++i) {
    unsigned digit = (unsigned char)s.data[i] - (unsigned)'0';
    if (digit > 9 || x > (UINT32_MAX - digit) / 10u) return 0;
    x = x * 10u + digit;
  }
  *out = x;
  return s.len != 0;
}

static int word(TextSpan s, const char *name) {
  return strlen(name) == s.len && !memcmp(s.data, name, s.len);
}

/* Verify that a closed value contains only concrete point data (no stuck
   Kan terms, path constructors, closures, or neutral expressions). */
static int concrete_point(Runner *r, const Value *root) {
  Machine *m = r->m;
  const Value *small[256];
  const Value **stk = small;
  size_t sp = 0, cap = 256;
  stk[sp++] = root;
  while (sp > 0) {
    const Value *v = stk[--sp];
    if (!v) return 0;
    if (!m->fuel) {
      exceeded(r, "no remaining data validation budget");
      return 0;
    }
    --m->fuel;
    if (v->kind == VAL_NAT || v->kind == VAL_TEXT) continue;
    if (v->kind != VAL_OP) return 0;
    uint32_t start = 0;
    if (v->op == OP_UNIT_VAL || v->op == OP_FLAG_YES || v->op == OP_FLAG_NO ||
        v->op == OP_NONE || v->op == OP_NIL) {
      if (v->argc != 0) return 0;
      continue;
    } else if (v->op == OP_INL || v->op == OP_INR || v->op == OP_SOME) {
      if (v->argc != 1) return 0;
    } else if (v->op == OP_PAIR || v->op == OP_CONS) {
      if (v->argc != 2) return 0;
    } else if (v->op == OP_CTOR) {
      if (v->inst >= m->ctor_count) return 0;
      const CtorInfo *ct = &m->ctors[v->inst];
      if (ct->interval_count || ct->family >= m->family_count) return 0;
      const FamilyInfo *fam = &m->families[ct->family];
      if (v->argc != fam->param_count + ct->field_count) return 0;
      start = fam->param_count;
    } else {
      return 0;
    }
    uint32_t need = v->argc - start;
    if (need > cap - sp) {
      size_t ncap = cap;
      while (ncap - sp < need) {
        if (ncap > SIZE_MAX / 2u) return 0;
        ncap *= 2u;
      }
      const Value **grown = alloc(r, ncap * sizeof *grown);
      if (!grown) return 0;
      memcpy(grown, stk, sp * sizeof *stk);
      stk = grown;
      cap = ncap;
    }
    for (uint32_t i = v->argc; i > start; --i)
      stk[sp++] = v->args[i - 1u];
  }
  return 1;
}

/* Names refer to values in the same checked program. Never parse a
   model response, a constructor or an expression out of the schedule. */
static const Value *named(Runner *r, TextSpan name, const Value *expected,
                          const Value *alternate, int *is_first) {
  Machine *m = r->m;
  for (uint32_t i = 0; i < m->def_count; ++i) {
    const DefInfo *d = &m->defs[i];
    if (d->origin != ORIGIN_PROGRAM || !word(name, d->name)) continue;
    int first = conv_values(m, 0, d->type, expected);
    if (!first && (!alternate || !conv_values(m, 0, d->type, alternate))) break;
    if (is_first) *is_first = first;
    const Value *v = def_value(m, i);
    if (val_is(v, OP_CTOR) && concrete_point(r, v)) return v;
    break;
  }
  if (!m->diag->set) invalid(r, "unknown name, non-point value or wrong type in the schedule");
  return NULL;
}

static Occurrence *occurrence(Runner *r, uint32_t id) {
  for (uint32_t i = 0; i < r->count; ++i)
    if (r->turns[i].id == id) return &r->turns[i];
  return NULL;
}

static int record(Runner *r, TextSpan *w, unsigned n) {
  uint32_t id, time;
  if (n < 2 || !natural(w[1], &id) || !id) return invalid(r, "expected a positive occurrence id");
  Occurrence *o = occurrence(r, id);
  if (word(w[0], "turn")) {
    if (n != 5 || o || r->count == TASK_PROMPTS_MAX || !natural(w[4], &time))
      return invalid(r, "expected turn ID AGENT PROMPT CLEANUP with a fresh id");
    o = &r->turns[r->count++];
    o->id = id;
    o->cleanup = time;
    o->agent = named(r, w[2], r->agent, NULL, NULL);
    o->prompt = o->agent ? named(r, w[3], r->prompt, NULL, NULL) : NULL;
    return o->prompt != NULL;
  }
  if (n != 4 || !word(w[0], "at") || !o || !natural(w[2], &time) ||
      (o->last && time < o->last->offset))
    return invalid(r, "expected at ID OFFSET VALUE in turn order after its declaration");
  Record *row = alloc(r, sizeof *row);
  if (!row) return 0;
  row->offset = time;
  row->payload = named(r, w[3], r->event, r->result, &row->notice);
  if (!row->payload) return 0;
  if (o->last) o->last->next = row;
  else o->first = row;
  o->last = row;
  return 1;
}

static int space(char c) {
  return c == ' ' || c == '\t' || c == '\r';
}

static int parse(Runner *r, const char *s, size_t len) {
  if (len > SOURCE_MAX_BYTES || (len && (!s || memchr(s, 0, len))) || !utf8_valid(s, len))
    return invalid(r, "expected a bounded UTF-8 schedule");
  unsigned rows = 0;
  for (size_t i = 0; i < len;) {
    unsigned n = 0;
    TextSpan words[5];
    while (i < len && s[i] != '\n' && s[i] != '#') {
      if (space(s[i])) {
        ++i;
        continue;
      }
      if (n == 5) return invalid(r, "too many fields in a schedule row");
      size_t start = i;
      while (i < len && s[i] != '\n' && s[i] != '#' && !space(s[i])) ++i;
      words[n].data = s + start;
      words[n++].len = i - start;
    }
    while (i < len && s[i] != '\n') ++i;
    if (i < len) ++i;
    if (!n) continue;
    if (++rows > WORLD_ROWS_MAX) return invalid(r, "too many schedule records");
    if (!record(r, words, n)) return 0;
  }
  return 1;
}

/* This cursor belongs only to the runner. Each observation consumes a
   notice slot or closes the cursor. The terminal does not use a slot. */
typedef struct {
  Occurrence *occurrence;
  const Record *cursor;
  const Value *state;
  TurnLimits limits;
  uint32_t start, remaining;
  char *preview;
  size_t used, capacity;
} TurnStream;

/* One finite owner per running description. All state stays on this
   job. The stream itself is retired before a successor can start. */
typedef struct {
  const Value *transition, *state;
  const Value *replies[TASK_PROMPTS_MAX], *summaries[TASK_PROMPTS_MAX];
  uint32_t count, fuel;
} Conversation;

struct Job {
  Job *parent, *left, *right;
  const Value *task, *result;
  TurnStream *turn;
  Conversation *dialog;
  int open;
  uint32_t time, stamp, seq;
  unsigned depth;
};

static void release_session(Runner *r, Job *j) {
  if (j->open) {
    ++r->report->closed;
    j->open = 0;
  }
}

static int begin_turn(Runner *r, Job *j, const Value *prompt) {
  Machine *m = r->m;
  const Value *const *args = j->task->args;
  TurnLimits l;
  if (!turn_limits(m, args[2], &l)) return 0;
  const TaskBudget *b = r->budget;
  uint32_t bytes = l.events * l.event_bytes;
  /* P and the cumulative reply cap bound all retained text. Check the
     corresponding reservation before the first serial prompt. */
  if (j->dialog && j->dialog->fuel > 1 &&
      b->session_bytes != (uint64_t)b->prompts * TEXT_BYTES_MAX + b->reply_bytes)
    return exceeded(r, "missing session history reservation");
  if (r->report->started >= b->prompts || l.events > b->events - r->held_events ||
      bytes > b->event_bytes - r->held_bytes || l.reply_bytes > b->reply_bytes - r->held_replies ||
      l.turn_ms > b->wall_ms - j->time)
    return exceeded(r, "turn exceeds the static reservation");
  /* Match by request. Equal requests use their explicit declaration
     order, which is transported with the occurrences on a swap. */
  Occurrence *o = NULL;
  for (uint32_t i = 0; i < r->count; ++i) {
    Occurrence *p = &r->turns[i];
    if (!p->issued && conv_values(m, 0, args[0], p->agent) &&
        conv_values(m, 0, prompt, p->prompt)) {
      o = p;
      break;
    }
  }
  if (!o) return invalid(r, "no unused occurrence for this Agent and Prompt");
  TurnStream *s = alloc(r, sizeof *s);
  if (!s) return 0;
  s->occurrence = o;
  s->cursor = o->first;
  s->limits = l;
  if (j->task->op != OP_CONVERSE) s->state = args[j->dialog ? 5 : 3];
  s->start = j->time;
  s->remaining = l.events;
  s->capacity = bytes;
  if (bytes && !(s->preview = alloc(r, bytes))) return 0;
  j->turn = s;
  if (j->open) ++r->report->reused;
  else {
    ++r->report->opened;
    j->open = 1;
  }
  o->issued = 1;
  o->active = j;
  r->held_events += l.events;
  r->held_bytes += bytes;
  r->held_replies += l.reply_bytes;
  ++r->report->started;
  return 1;
}

static uint32_t wake(const TurnStream *s) {
  return s->start + (s->cursor && s->cursor->offset < s->limits.turn_ms ?
                     s->cursor->offset : s->limits.turn_ms);
}

static int close_turn(Runner *r, TurnStream *s, uint32_t at, int cleanup) {
  Occurrence *o = s->occurrence;
  if (!o->active) return invalid(r, "turn has already closed");
  o->active = NULL;
  s->cursor = NULL;
  uint32_t delay = 0;
  if (cleanup) delay = o->cleanup < s->limits.cleanup_ms ? o->cleanup : s->limits.cleanup_ms;
  if (at > r->budget->wall_ms || delay > r->budget->wall_ms - at)
    return exceeded(r, "cleanup exceeds the wall reservation");
  if (at + delay > r->report->settled) r->report->settled = at + delay;
  return 1;
}

static const Value *fault(Runner *r, uint32_t tag) {
  const Value *args[3] = {r->result->args[0], r->result->args[1],
                          data_point(r->m, "Fault", tag, NULL, 0)};
  return data_point(r->m, "Result", 1, args, 3);
}

static const Value *observe(Runner *r, const Value *fn, const Value *state, const Value *item) {
  const Value *step = apply_value(r->m, fn, state);
  return step ? apply_value(r->m, step, item) : NULL;
}

static const Value *ordered(Machine *m, const Value *const *items, uint32_t n) {
  const Value *list = val_make(m, OP_NIL, 0, 0, NULL, NULL, NULL);
  while (list && n) list = val_make(m, OP_CONS, 0, 2, items[--n], list, NULL);
  return list;
}

static int finish_dialog(Runner *r, Job *j, const Value *summary, const Value *end) {
  Machine *m = r->m;
  Conversation *d = j->dialog;
  int keep = j->task->op == OP_WATCH_DIALOG;
  if (d->count >= d->fuel || (keep && !summary)) return 0;
  if (keep) d->summaries[d->count] = summary;
  const Value *error = NULL;
  if (end->inst == m->families[r->result->inst].first_ctor) {
    const Value *reply = end->args[2];
    d->replies[d->count++] = reply;
    if (d->count < d->fuel) {
      ++r->report->steps;
      const Value *next = observe(r, d->transition, d->state, reply);
      if (val_is(next, OP_SOME) && val_is(next->args[0], OP_PAIR)) {
        d->state = next->args[0]->args[1];
        return begin_turn(r, j, next->args[0]->args[0]);
      }
      if (!val_is(next, OP_NONE)) return exceeded(r, "expected a concrete dialog step");
    }
  } else {
    error = end->args[2];
    ++d->count;
  }
  release_session(r, j);
  const Value *replies = error ? NULL : ordered(m, d->replies, d->count);
  j->result = dialog_result(m, replies, error);
  if (keep) j->result = val_make(m, OP_PAIR, 0, 2, j->result,
                                 ordered(m, d->summaries, d->count), NULL);
  return j->result != NULL;
}

/* Event payloads cost their UTF-8 length or the two bounded Tool tags.
   The terminal is measured against its own reply cap. A refusal to
   accept a notice consumes no observer step and yields Over exactly once. */
static int advance(Runner *r, Job *j) {
  Machine *m = r->m;
  TurnStream *s = j->turn;
  uint32_t now = wake(s);
  const Record *row = s->cursor;
  const Value *end = NULL;
  int stop = 1;
  if (!row || row->offset >= s->limits.turn_ms) {
    end = fault(r, 1); /* TimedOut */
  } else if (row->notice) {
    const Value *e = row->payload;
    uint32_t tag = e->inst - m->families[r->event->inst].first_ctor;
    if (tag > 2 || e->argc != 1 || (tag < 2 && e->args[0]->kind != VAL_TEXT))
      return invalid(r, "malformed Event value");
    size_t bytes = tag == 2 ? 2 : e->args[0]->text.len;
    if (!s->remaining || bytes > s->limits.event_bytes) {
      end = fault(r, 2); /* Over */
    } else {
      --s->remaining;
      s->cursor = row->next;
      if (tag < 2) {
        if (tag == 1) s->used = 0;
        if (bytes > s->capacity - s->used) return exceeded(r, "provisional text exceeds notice budget");
        if (bytes) memcpy(s->preview + s->used, e->args[0]->text.data, bytes);
        s->used += bytes;
      }
      ++r->report->events;
      if (j->task->op == OP_CONVERSE) return 1;
      s->state = observe(r, j->task->args[j->dialog ? 6 : 4], s->state, e);
      return s->state != NULL;
    }
  } else {
    end = row->payload;
    uint32_t tag = end->inst - m->families[r->result->inst].first_ctor;
    if (tag > 1 || end->argc != 3) return invalid(r, "malformed turn result");
    stop = 0;
    if (!tag) {
      const Value *reply = end->args[2];
      if (!val_is(reply, OP_CTOR) || reply->argc != 2 || reply->args[0]->kind != VAL_TEXT)
        return invalid(r, "expected a concrete reply");
      if (reply->args[0]->text.len > s->limits.reply_bytes) {
        end = fault(r, 2);
        stop = 1;
      }
    }
  }
  if (!end || !close_turn(r, s, now, stop)) return 0;
  ++r->report->terminals;
  r->report->preview.data = s->preview;
  r->report->preview.len = s->used;
  j->turn = NULL;
  j->time = now;
  j->stamp = s->occurrence->id;
  j->seq = ++r->seq;
  if (j->dialog) {
    const Value *summary = j->task->op == OP_WATCH_DIALOG ?
                           observe(r, j->task->args[7], s->state, end) : NULL;
    return finish_dialog(r, j, summary, end);
  }
  release_session(r, j);
  j->result = observe(r, j->task->args[5], s->state, end);
  return j->result != NULL;
}

typedef struct {
  const Value *a, *b;
} CmpPair;

/* Pure completions can coincide even without a scheduled turn. Use a
   total order of closed data, independent of the Task syntax and of how
   the competitors were grouped. Never depend on a truncated rendering. */
static int compare_data(Runner *r, const Value *a, const Value *b) {
  if (!concrete_point(r, a) || !concrete_point(r, b)) {
    if (!r->m->diag->set)
      invalid(r, "a pure completion did not produce closed point data");
    return 0;
  }
  CmpPair small[256];
  CmpPair *stk = small;
  size_t sp = 0, cap = 256;
  stk[sp].a = a;
  stk[sp++].b = b;
  while (sp > 0) {
    const Value *x = stk[--sp].a;
    const Value *y = stk[sp].b;
    if (x == y) continue;
    if (!r->m->fuel) {
      exceeded(r, "no remaining comparison budget");
      return 0;
    }
    --r->m->fuel;
    if (x->kind != y->kind) return x->kind < y->kind ? -1 : 1;
    if (x->kind == VAL_TEXT) {
      int cmp = text_order(x->text, y->text);
      if (cmp) return cmp;
      continue;
    }
    if (x->kind == VAL_NAT) {
      if (x->nat != y->nat) return x->nat < y->nat ? -1 : 1;
      continue;
    }
    if (x->kind != VAL_OP) {
      invalid(r, "a pure completion did not produce closed point data");
      return 0;
    }
    if (x->op != y->op || x->inst != y->inst) {
      int by_name = strcmp(op_name(r->m, x->op, x->inst, x->field),
                           op_name(r->m, y->op, y->inst, y->field));
      if (by_name) return by_name;
      if (x->op != y->op) return x->op < y->op ? -1 : 1;
      return x->inst < y->inst ? -1 : 1;
    }
    if (x->argc != y->argc) return x->argc < y->argc ? -1 : 1;
    uint32_t start = 0;
    if (x->op == OP_CTOR && x->inst < r->m->ctor_count) {
      uint32_t fam = r->m->ctors[x->inst].family;
      if (fam < r->m->family_count) start = r->m->families[fam].param_count;
    }
    if (x->argc <= start) continue;
    uint32_t need = x->argc - start;
    if (need > cap - sp) {
      size_t ncap = cap;
      while (ncap - sp < need) {
        if (ncap > SIZE_MAX / 2u) {
          exceeded(r, "comparison stack overflow");
          return 0;
        }
        ncap *= 2u;
      }
      CmpPair *grown = alloc(r, ncap * sizeof *grown);
      if (!grown) return 0;
      memcpy(grown, stk, sp * sizeof *stk);
      stk = grown;
      cap = ncap;
    }
    for (uint32_t i = x->argc; i > start; --i) {
      stk[sp].a = x->args[i - 1u];
      stk[sp++].b = y->args[i - 1u];
    }
  }
  return 0;
}

static int cancel(Runner *r, Job *j, uint32_t at) {
  if (!j || j->result) return 1;
  if (j->turn) {
    ++r->report->cancelled;
    release_session(r, j);
    return close_turn(r, j->turn, at, 1);
  }
  return cancel(r, j->left, at) && cancel(r, j->right, at);
}

static void complete(Job *j, const Job *child) {
  j->result = child->result;
  j->time = child->time;
  j->stamp = child->stamp;
  j->seq = child->seq;
}

static Job *start(Runner *r, Job *parent, const Value *task, uint32_t at, uint32_t stamp, uint32_t seq);

/* Propagate a completion only through its live ancestors. A completed
   child passes on its original stamp, never its cleanup time. */
static int resolve(Runner *r, Job *j) {
  Job *x = j->left;
  Job *y = j->right;
  if (j->task->op == OP_THEN) {
    if (!x->result) return 1;
    if (!y) {
      const Value *next = apply_value(r->m, j->task->args[1], x->result);
      if (!next) return 0;
      j->right = y = start(r, j, next, x->time, x->stamp, x->seq);
      if (!y) return 0;
    }
    if (y->result) complete(j, y);
    return 1;
  }
  if (j->task->op == OP_BOTH) {
    if (!x->result || !y->result) return 1;
    complete(j, x->seq > y->seq ? x : y);
    j->result = val_make(r->m, OP_PAIR, 0, 2, x->result, y->result, NULL);
    return j->result != NULL;
  }
  if (!x->result && !y->result) return 1;
  /* Scheduled terminals are dispatched singly in total order. Only
     immediate values can already be ready on both sides. */
  if (x->result && y->result) {
    int cmp = compare_data(r, x->result, y->result);
    if (r->m->diag->set) return 0;
    complete(j, cmp <= 0 ? x : y);
    return 1;
  }
  complete(j, x->result ? x : y);
  return cancel(r, x->result ? y : x, j->time);
}

static Job *start(Runner *r, Job *parent, const Value *task, uint32_t at, uint32_t stamp, uint32_t seq) {
  unsigned depth = parent ? parent->depth + 1u : 1u;
  if (depth > TASK_DEPTH_MAX || ++r->jobs > TASK_NODES_MAX || at > r->budget->wall_ms) {
    exceeded(r, "task tree exceeds its execution envelope");
    return NULL;
  }
  Job *j = alloc(r, sizeof *j);
  if (!j) return NULL;
  j->parent = parent;
  j->task = task;
  j->time = at;
  j->stamp = stamp;
  j->seq = seq;
  j->depth = depth;
  if (val_is(task, OP_DONE)) {
    j->result = task->args[1];
    return j;
  }
  if (val_is(task, OP_CONVERSE) || val_is(task, OP_WATCH_DIALOG)) {
    const Value *fuel = task->args[3], *d = task->args[4];
    if (fuel->kind != VAL_NAT || !fuel->nat || fuel->nat > TASK_PROMPTS_MAX ||
        !val_is(d, OP_DIALOG_INTRO)) {
      exceeded(r, "expected a finite closed dialog");
      return NULL;
    }
    j->dialog = alloc(r, sizeof *j->dialog);
    if (!j->dialog) return NULL;
    j->dialog->transition = d->args[1];
    j->dialog->state = d->args[2];
    j->dialog->fuel = (uint32_t)fuel->nat;
  }
  if (j->dialog || val_is(task, OP_WATCH)) return begin_turn(r, j, task->args[1]) ? j : NULL;
  if (!val_is(task, OP_BOTH) && !val_is(task, OP_RACE) && !val_is(task, OP_THEN)) {
    exceeded(r, "expected a closed Task point");
    return NULL;
  }
  j->left = start(r, j, task->args[0], at, stamp, seq);
  if (!j->left) return NULL;
  if (task->op != OP_THEN) {
    j->right = start(r, j, task->args[1], at, stamp, seq);
    if (!j->right) return NULL;
  }
  return resolve(r, j) ? j : NULL;
}

static int execute(Runner *r, const Value *task) {
  Job *root = start(r, NULL, task, 0, 0, 0);
  if (!root) return 0;
  while (!root->result) {
    /* Reconsider newly ready work at the same virtual instant. An
       offset-zero continuation follows the completion that enabled it. */
    Job *next = NULL;
    uint32_t time = 0, id = 0;
    for (uint32_t i = 0; i < r->count; ++i) {
      Occurrence *o = &r->turns[i];
      if (!o->active) continue;
      uint32_t t = wake(o->active->turn);
      if (!next || t < time || (t == time && o->id < id)) {
        time = t;
        id = o->id;
        next = o->active;
      }
    }
    if (!next) return invalid(r, "no live occurrence for a suspended task");
    if (!advance(r, next)) {
      /* A failed close may already have unlinked the turn. The outer
         cancellation pass can only see still-active occurrences. */
      release_session(r, next);
      return 0;
    }
    while (next->result && next->parent) {
      next = next->parent;
      if (!resolve(r, next)) return 0;
    }
  }
  MockReport *out = r->report;
  if (out->started != out->terminals + out->cancelled || out->opened != out->closed)
    return invalid(r, "an occurrence is still live at exit");
  if (!concrete_point(r, root->result))
    return r->m->diag->set ? 0 : invalid(r, "a completion did not produce closed point data");
  out->result = root->result;
  out->finished = root->time;
  out->stamp = root->stamp;
  return !r->m->diag->set;
}

static int check_args(Runner *r, int argc, char **argv) {
  if (argc < 0 || (unsigned)argc > r->budget->inputs)
    return diag_fail(r->m->diag, "INPUT_LIMIT", r->m->def, "too many input arguments");
  for (int i = 0; i < argc; ++i) {
    size_t len = 0;
    while (len <= r->budget->input_bytes && argv[i][len]) ++len;
    if (len > r->budget->input_bytes || !text_valid(argv[i], len))
      return diag_fail(r->m->diag, "INPUT_LIMIT", r->m->def, "input %d is oversized or invalid UTF-8", i);
    r->input_ms += (uint32_t)len + 1u;
  }
  return 1;
}

int mock_run(Machine *m, uint32_t index, const TaskBudget *budget,
             const char *world, size_t len, int argc, char **argv, MockReport *out) {
  Runner r = {0};
  r.m = m;
  r.budget = budget;
  r.report = out;
  memset(out, 0, sizeof *out);
  if (index >= m->def_count || !budget->wall_ms) return exceeded(&r, "expected a bounded Task or Entry");
  if ((uint64_t)budget->event_bytes + budget->reply_bytes + budget->session_bytes > TASK_STORAGE_MAX)
    return exceeded(&r, "storage exceeds the Task quota");
  DefInfo *d = &m->defs[index];
  m->def = d->name;
  m->fuel = EVAL_FUEL_STEPS;
  int entry = task_entry(m, d->type);
  if (!entry && !val_is(d->type, OP_TASK)) return exceeded(&r, "choose a closed Task or Entry");
  if (!check_args(&r, argc, argv)) return 0;
  r.event = data_type(m, "Event");
  r.result = turn_result_type(m);
  r.agent = data_type(m, "Agent");
  r.prompt = data_type(m, "Prompt");
  if (!r.event || !r.result || !r.agent || !r.prompt || !parse(&r, world, len)) return 0;
  const Value *task = def_value(m, index);
  if (entry) {
    if (!val_is(task, OP_CTOR) || task->argc != 2) return exceeded(&r, "expected an entry point");
    const Value *args = val_make(m, OP_NIL, 0, 0, NULL, NULL, NULL);
    for (int i = argc; args && i > 0; --i) {
      TextSpan s = {argv[i - 1], strlen(argv[i - 1])};
      args = val_make(m, OP_CONS, 0, 2, val_text(m, s), args, NULL);
    }
    task = args ? apply_value(m, task->args[1], args) : NULL;
  }
  if (!task || !execute(&r, task)) {
    /* A failed continuation can leave siblings suspended even when
       construction of their parent did not return a complete tree. */
    for (uint32_t i = 0; i < r.count; ++i) {
      Job *j = r.turns[i].active;
      if (j) cancel(&r, j, out->settled > j->time ? out->settled : j->time);
    }
    return 0;
  }
  /* Virtual elapsed time includes the last cleanup. Charge per-turn
     setup and terminal handling, observed notices and the evaluator's
     actual tick count in addition to the input and fixed overhead. */
  if (m->fuel > EVAL_FUEL_STEPS) return exceeded(&r, "invalid evaluator accounting");
  uint64_t ms = (uint64_t)out->settled + 2u + r.input_ms + 2u * out->started +
                out->events + (EVAL_FUEL_STEPS - m->fuel + 999u) / 1000u;
  if (ms > budget->wall_ms) return exceeded(&r, "mock execution exceeded the derived wall bound");
  out->charged_ms = (uint32_t)ms;
  return 1;
}
