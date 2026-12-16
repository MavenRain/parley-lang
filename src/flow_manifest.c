/* The manifest lives in the same module as the checked control tree.
   Names come from the lexer. Every user Text is represented by hex bytes.
   The offline dictionary includes only concrete, named schedule points. */
#include "flow.h"
#include "front/data.h"
#include "front/text.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  char *data;
  size_t used;
  int full;
} Json;

static void append(Json *j, const char *fmt, ...) {
  if (j->full) return;
  size_t avail = FLOW_DATA_MAX - j->used;
  va_list args;
  va_start(args, fmt);
  int n = vsnprintf(j->data + j->used, avail, fmt, args);
  va_end(args);
  if (n < 0 || (size_t)n >= avail) j->full = 1;
  else j->used += (size_t)n;
}

static int identifier(const char *s) {
  if (!s || !*s) return 0;
  if (!(*s >= 'a' && *s <= 'z') && !(*s >= 'A' && *s <= 'Z') && *s != '_') return 0;
  for (++s; *s; ++s)
    if (!(*s >= 'a' && *s <= 'z') && !(*s >= 'A' && *s <= 'Z') &&
        !(*s >= '0' && *s <= '9') && *s != '_' && *s != '\'') return 0;
  return 1;
}

static int hex(Json *j, const Value *v) {
  const char *digit = "0123456789abcdef";
  if (!v || v->kind != VAL_TEXT || v->text.len > TEXT_BYTES_MAX ||
      !text_valid(v->text.data, v->text.len)) return 0;
  if (j->full || 2*v->text.len + 2 >= FLOW_DATA_MAX - j->used) {
    j->full = 1;
    return 0;
  }
  j->data[j->used++] = '"';
  for (size_t i = 0; i < v->text.len; ++i) {
    unsigned char c = (unsigned char)v->text.data[i];
    j->data[j->used++] = digit[c >> 4];
    j->data[j->used++] = digit[c & 15];
  }
  j->data[j->used++] = '"';
  j->data[j->used] = 0;
  return 1;
}

static int point(Machine *m, const Value *v) {
  if (!val_is(v, OP_CTOR) || v->inst >= m->ctor_count) return -1;
  const CtorInfo *c = &m->ctors[v->inst];
  const FamilyInfo *t = &m->families[c->family];
  if (c->interval_count || v->argc != t->param_count + c->field_count) return -1;
  return (int)(v->inst - t->first_ctor);
}

static int schedule_value(Machine *m, Json *j, char type, const Value *v) {
  int tag = point(m, v);
  if (tag < 0) return 0;
  if (type == 'P') return !tag && v->argc == 1 && hex(j, v->args[0]);
  append(j, "%d,", tag);
  if (type == 'A') {
    if (tag > 2 || v->argc != 2 || !hex(j, v->args[0])) return 0;
    int mode = point(m, v->args[1]);
    append(j, ",%d", mode);
    return mode >= 0 && mode <= 1;
  }
  if (type == 'E') {
    if (v->argc != 1) return 0;
    const Value *e = v->args[0];
    if (tag < 2) return hex(j, e);
    if (tag != 2 || !val_is(e, OP_PAIR) || e->argc != 2) return 0;
    int k = point(m, e->args[0]), p = point(m, e->args[1]);
    append(j, "%d,%d", k, p);
    return k >= 0 && k < 4 && p >= 0 && p < 5;
  }
  if (type != 'R' || v->argc != 3) return 0;
  const Value *r = v->args[2];
  int kind = point(m, r);
  if (kind < 0) return 0;
  if (tag == 1) {
    if (kind > 7 || r->argc != (uint32_t)(kind == 7)) return 0;
    append(j, "%d", kind);
    if (kind != 7) return 1;
    int reason = point(m, r->args[0]);
    append(j, ",%d", reason);
    return reason >= 0 && reason < 5;
  }
  if (tag || kind || r->argc != 2 || !hex(j, r->args[0])) return 0;
  const Value *usage = r->args[1];
  if (point(m, usage) || usage->argc != 5) return 0;
  for (unsigned i = 0; i < 5; ++i) {
    const Value *a = usage->args[i];
    if (val_is(a, OP_NONE) && !a->argc) append(j, ",null");
    else if (val_is(a, OP_SOME) && a->argc == 1 && a->args[0]->kind == VAL_NAT)
      append(j, ",\"%llu\"", (unsigned long long)a->args[0]->nat);
    else return 0;
  }
  return 1;
}

static int dictionary(Machine *m, Json *j) {
  const Value *types[] = {data_type(m, "Agent"), data_type(m, "Prompt"),
                          data_type(m, "Event"), turn_result_type(m)};
  const char *kinds = "APER";
  unsigned count = 0;
  for (uint32_t i = 0; i < m->def_count && !j->full && !m->diag->set; ++i) {
    const DefInfo *d = &m->defs[i];
    if (d->origin != ORIGIN_PROGRAM || !identifier(d->name)) continue;
    for (unsigned k = 0; k < 4; ++k) {
      if (!types[k]) return 0;
      if (!conv_values(m, 0, d->type, types[k])) continue;
      const Value *v = def_value(m, i);
      if (!v) return 0;
      size_t before = j->used;
      append(j, "%s[\"%s\",\"%c\",", count ? "," : "", d->name, kinds[k]);
      if (schedule_value(m, j, kinds[k], v)) {
        append(j, "]");
        ++count;
      } else j->used = before;
      break;
    }
  }
  return !j->full && !m->diag->set;
}

int flow_manifest(Machine *m, Flow *f) {
  const TaskBudget *b = &f->budget;
  const char *entry = m->def;
  if (!identifier(entry)) return diag_fail(m->diag, "WASM_ENTRY", entry, "invalid entry name");
  Json j = {malloc(FLOW_DATA_MAX), 0, 0};
  if (!j.data) return diag_fail(m->diag, "OOM", entry, "no room for the manifest");
  append(&j, "{\"abi\":%u,\"entry\":\"%s\",\"p\":%u,\"w\":%u,"
         "\"events\":%u,\"eventBytes\":%u,\"replyBytes\":%u,"
         "\"inputCount\":%u,\"inputBytes\":%u,\"writes\":%d,"
         "\"pages\":%u,\"stack\":%u,\"locals\":%u,\"steps\":%u,"
         "\"size\":%u,\"heap\":%u,\"arena\":%u,\"output\":%u,"
         "\"slots\":%u,\"providers\":%u,\"turns\":[",
         FLOW_ABI, entry, b->prompts, b->wall_ms, b->events, b->event_bytes, b->reply_bytes,
         b->inputs, b->input_bytes, b->writes, f->pages, f->stack, f->locals, f->steps,
         f->size, f->heap, f->arena, TEXT_BYTES_MAX, b->prompts, f->providers);
  for (uint32_t i = 0; i < f->turn_count; ++i)
    append(&j, "%s%u", i ? "," : "", f->turns[i]);
  if (f->serial)
    append(&j, "],\"sessionBytes\":%u,\"names\":[", b->session_bytes);
  else append(&j, "],\"names\":[");
  m->fuel = EVAL_FUEL_STEPS;
  int ok = !b->prompts || dictionary(m, &j);
  append(&j, "]}");
  m->def = entry;
  if (!ok || j.full || m->diag->set) {
    free(j.data);
    if (m->diag->set) return 0;
    return diag_fail(m->diag, "WASM_RESERVE", entry, "mock manifest is too large");
  }
  f->manifest = j.data;
  return 1;
}
