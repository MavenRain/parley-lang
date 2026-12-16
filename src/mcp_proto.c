/* Port of the errand-lang stdio transport at the revision in PIN. */
#include "mcp_proto.h"
#include "front/json.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MCP_CHUNK_MIN 65536u
#define MCP_ARENA_MAX (256u << 20)
#define MCP_RESP_RETAIN_MAX 65536u
#define MCP_LINE_RETAIN_MAX 65536u
#define MCP_KEYSET_INIT_CAP 64u

typedef union McpAlign {
  void *p;
  size_t z;
  uint64_t u;
  double d;
} McpAlign;

#define MCP_ALIGN (sizeof(McpAlign))

typedef struct McpChunk {
  struct McpChunk *next;
  size_t cap;
  size_t used;
} McpChunk;

typedef enum McpValKind {
  MCP_VAL_NULL = 0,
  MCP_VAL_BOOL,
  MCP_VAL_INT,
  MCP_VAL_DECIMAL,
  MCP_VAL_STR,
  MCP_VAL_ARRAY,
  MCP_VAL_OBJECT
} McpValKind;

typedef struct McpNode McpNode;

typedef struct McpMember {
  const char *key;
  size_t key_len;
  const McpNode *val;
  struct McpMember *next;
} McpMember;

struct McpNode {
  McpValKind kind;
  size_t n;
  const char *s;
  McpMember *first;
};

typedef struct McpKeySlot {
  const void *obj;
  const char *key;
  size_t key_len;
  uint64_t hash;
} McpKeySlot;

typedef struct McpParse {
  McpServer *srv;
  McpKeySlot *keys;
  size_t key_cap;
  size_t key_used;
  int oom;
} McpParse;

typedef struct McpToolSpec {
  const char *name;
  const char *arg;
  const char *second;
  int optional;
  const char *desc;
} McpToolSpec;

/* Supported MCP protocol revisions, latest first. */
static const char *const MCP_PROTO_VERSIONS[] = {
  "2025-11-25",
  "2025-06-18"
};

#define MCP_PROTO_VERSION_COUNT (sizeof(MCP_PROTO_VERSIONS) / sizeof(MCP_PROTO_VERSIONS[0]))

/* The schema and the request validator share this table. */
static const McpToolSpec MCP_TOOLS[MCP_TOOL_COUNT] = {
  {"check", "source", NULL, 0, "Check an independent Parley program."},
  {"add", "source", NULL, 0, "Check and store definitions and recheck affected uses."},
  {"callers", "target", NULL, 0, "List direct callers."},
  {"type", "target", NULL, 0, "Show the checked type."},
  {"dependents", "target", NULL, 0, "List transitive dependents."},
  {"find", "signature", NULL, 0, "Find definitions by type."},
  {"rename", "old", "new", 0, "Rename a stored definition."},
  {"why", "code", NULL, 0, "Explain a diagnostic code."},
  {"build", "source", "entry", 1, "Return a checked workflow launcher as text."}
};

/* Static JSON-RPC error lines used when no id applies or on host OOM. */
static const char MCP_ERR_PARSE[] =
  "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32700,\"message\":\"Parse error\"}}";
static const char MCP_ERR_INVALID_REQ[] =
  "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32600,\"message\":\"Invalid Request\"}}";
static const char MCP_ERR_INTERNAL[] =
  "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,\"message\":\"Internal error\"}}";

static const char MCP_OVERFLOW_HINT[] =
  "response exceeds the 8 MiB limit (MCP_RESPONSE_MAX = 8388608 bytes)";
static const char MCP_BAD_UTF8_HINT[] =
  "tool output is not valid UTF-8";
static const char MCP_NO_TOOL_HINT[] =
  "tool handler not configured";

/* Immutable singleton nodes returned by JsonSink without arena allocation. */
static McpNode MCP_NODE_NULL = {MCP_VAL_NULL, 0u, NULL, NULL};
static McpNode MCP_NODE_TRUE = {MCP_VAL_BOOL, 1u, NULL, NULL};
static McpNode MCP_NODE_FALSE = {MCP_VAL_BOOL, 0u, NULL, NULL};
static McpNode MCP_NODE_DECIMAL = {MCP_VAL_DECIMAL, 0u, NULL, NULL};
static McpNode MCP_NODE_ARRAY = {MCP_VAL_ARRAY, 0u, NULL, NULL};
static McpNode MCP_NODE_DUMMY = {MCP_VAL_NULL, 0u, NULL, NULL};
static McpMember MCP_MEMBER_DUMMY = {NULL, 0u, NULL, NULL};

/* Strict RFC 3629 UTF-8 validator: rejects overlongs, surrogates, > U+10FFFF. */
static int mcp_utf8_valid(const char *s, size_t len) {
  size_t i = 0u;
  while (i < len) {
    unsigned char b0 = (unsigned char)s[i];
    if (b0 <= 0x7Fu) {
      i += 1u;
    } else if (b0 >= 0xC2u && b0 <= 0xDFu) {
      if (len - i < 2u)
        return 0;
      if (((unsigned char)s[i + 1u] & 0xC0u) != 0x80u)
        return 0;
      i += 2u;
    } else if (b0 == 0xE0u) {
      unsigned char b1;
      if (len - i < 3u)
        return 0;
      b1 = (unsigned char)s[i + 1u];
      if (b1 < 0xA0u || b1 > 0xBFu)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      i += 3u;
    } else if ((b0 >= 0xE1u && b0 <= 0xECu) || (b0 >= 0xEEu && b0 <= 0xEFu)) {
      if (len - i < 3u)
        return 0;
      if (((unsigned char)s[i + 1u] & 0xC0u) != 0x80u)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      i += 3u;
    } else if (b0 == 0xEDu) {
      unsigned char b1;
      if (len - i < 3u)
        return 0;
      b1 = (unsigned char)s[i + 1u];
      if (b1 < 0x80u || b1 > 0x9Fu)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      i += 3u;
    } else if (b0 == 0xF0u) {
      unsigned char b1;
      if (len - i < 4u)
        return 0;
      b1 = (unsigned char)s[i + 1u];
      if (b1 < 0x90u || b1 > 0xBFu)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      if (((unsigned char)s[i + 3u] & 0xC0u) != 0x80u)
        return 0;
      i += 4u;
    } else if (b0 >= 0xF1u && b0 <= 0xF3u) {
      if (len - i < 4u)
        return 0;
      if (((unsigned char)s[i + 1u] & 0xC0u) != 0x80u)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      if (((unsigned char)s[i + 3u] & 0xC0u) != 0x80u)
        return 0;
      i += 4u;
    } else if (b0 == 0xF4u) {
      unsigned char b1;
      if (len - i < 4u)
        return 0;
      b1 = (unsigned char)s[i + 1u];
      if (b1 < 0x80u || b1 > 0x8Fu)
        return 0;
      if (((unsigned char)s[i + 2u] & 0xC0u) != 0x80u)
        return 0;
      if (((unsigned char)s[i + 3u] & 0xC0u) != 0x80u)
        return 0;
      i += 4u;
    } else {
      return 0;
    }
  }
  return 1;
}

/* Per-step arena helpers. */
static size_t mcp_align_up(size_t n) {
  size_t mask = MCP_ALIGN - 1u;
  if (n > SIZE_MAX - mask)
    return 0u;
  return (n + mask) & ~mask;
}

static void *mcp_arena_alloc(McpServer *s, size_t size) {
  size_t hdr = mcp_align_up(sizeof(McpChunk));
  McpChunk *c = s->chunks;
  size_t cap;
  McpChunk *nc;
  if (size == 0u)
    size = 1u;
  if (c != NULL) {
    size_t off = mcp_align_up(c->used);
    if (off >= c->used && size <= c->cap && off <= c->cap - size) {
      char *base = (char *)c + hdr;
      c->used = off + size;
      return base + off;
    }
  }
  cap = size > MCP_CHUNK_MIN ? size : MCP_CHUNK_MIN;
  if (cap > MCP_ARENA_MAX - hdr || hdr + cap > MCP_ARENA_MAX - s->arena_live)
    return NULL;
  nc = (McpChunk *)malloc(hdr + cap);
  if (nc == NULL)
    return NULL;
  nc->next = s->chunks;
  nc->cap = cap;
  nc->used = size;
  s->chunks = nc;
  s->arena_live += hdr + cap;
  if (s->arena_live > s->arena_peak)
    s->arena_peak = s->arena_live;
  return (char *)nc + hdr;
}

static char *mcp_arena_strdup(McpServer *s, const char *bytes, size_t len) {
  char *p;
  if (len > SIZE_MAX - 1u)
    return NULL;
  p = (char *)mcp_arena_alloc(s, len + 1u);
  if (p == NULL)
    return NULL;
  if (len > 0u)
    memcpy(p, bytes, len);
  p[len] = '\0';
  return p;
}

static void mcp_arena_reset(McpServer *s) {
  McpChunk *c = s->chunks;
  while (c != NULL) {
    McpChunk *next = c->next;
    free(c);
    c = next;
  }
  s->chunks = NULL;
  s->arena_live = 0u;
}

/* Duplicate-key open-addressing hash set keyed by (object, key bytes). */
static uint64_t mcp_key_hash(const void *obj, const char *key, size_t key_len) {
  uint64_t h = 14695981039346656037ull;
  uintptr_t ptr = (uintptr_t)obj;
  size_t i;
  for (i = 0u; i < sizeof(ptr); i++) {
    h ^= (uint64_t)(ptr & 0xFFu);
    h *= 1099511628211ull;
    ptr >>= 8;
  }
  h ^= 0xFFu;
  h *= 1099511628211ull;
  for (i = 0u; i < key_len; i++) {
    h ^= (uint64_t)(unsigned char)key[i];
    h *= 1099511628211ull;
  }
  return h;
}

static int mcp_keyset_grow(McpParse *p, size_t new_cap) {
  McpKeySlot *nt;
  size_t bytes;
  size_t i;
  if (new_cap > SIZE_MAX / sizeof(McpKeySlot)) {
    p->oom = 1;
    return 0;
  }
  bytes = new_cap * sizeof(McpKeySlot);
  nt = (McpKeySlot *)mcp_arena_alloc(p->srv, bytes);
  if (nt == NULL) {
    p->oom = 1;
    return 0;
  }
  memset(nt, 0, bytes);
  for (i = 0u; i < p->key_cap; i++) {
    if (p->keys[i].obj != NULL) {
      size_t idx = (size_t)(p->keys[i].hash & (uint64_t)(new_cap - 1u));
      while (nt[idx].obj != NULL)
        idx = (idx + 1u) & (new_cap - 1u);
      nt[idx] = p->keys[i];
    }
  }
  p->keys = nt;
  p->key_cap = new_cap;
  return 1;
}

static int mcp_keyset_insert(McpParse *p, const void *obj, const char *key,
                             size_t key_len, int *dup) {
  uint64_t h;
  size_t idx;
  if (p->keys == NULL) {
    if (!mcp_keyset_grow(p, MCP_KEYSET_INIT_CAP))
      return 0;
  } else if ((p->key_used + 1u) * 2u > p->key_cap) {
    if (p->key_cap > SIZE_MAX / 2u) {
      p->oom = 1;
      return 0;
    }
    if (!mcp_keyset_grow(p, p->key_cap * 2u))
      return 0;
  }
  h = mcp_key_hash(obj, key, key_len);
  idx = (size_t)(h & (uint64_t)(p->key_cap - 1u));
  for (;;) {
    McpKeySlot *slot = &p->keys[idx];
    if (slot->obj == NULL) {
      slot->obj = obj;
      slot->key = key;
      slot->key_len = key_len;
      slot->hash = h;
      p->key_used++;
      *dup = 0;
      return 1;
    }
    if (slot->obj == obj && slot->hash == h && slot->key_len == key_len &&
        (key_len == 0u || memcmp(slot->key, key, key_len) == 0)) {
      *dup = 1;
      return 1;
    }
    idx = (idx + 1u) & (p->key_cap - 1u);
  }
}

/* JsonSink implementation building a minimal arena DOM. */
static void *mcp_sink_null(void *ctx) {
  (void)ctx;
  return &MCP_NODE_NULL;
}

static void *mcp_sink_bool(void *ctx, int b) {
  (void)ctx;
  return b ? &MCP_NODE_TRUE : &MCP_NODE_FALSE;
}

static void *mcp_sink_int(void *ctx, const char *digits, size_t len) {
  McpParse *p = (McpParse *)ctx;
  McpNode *node;
  char *copy;
  if (p->oom)
    return &MCP_NODE_DUMMY;
  node = (McpNode *)mcp_arena_alloc(p->srv, sizeof(McpNode));
  copy = mcp_arena_strdup(p->srv, digits, len);
  if (node == NULL || copy == NULL) {
    p->oom = 1;
    return &MCP_NODE_DUMMY;
  }
  node->kind = MCP_VAL_INT;
  node->n = len;
  node->s = copy;
  node->first = NULL;
  return node;
}

static void *mcp_sink_decimal(void *ctx, const char *text, size_t len) {
  (void)ctx;
  (void)text;
  (void)len;
  return &MCP_NODE_DECIMAL;
}

static void *mcp_sink_text(void *ctx, const char *utf8, size_t len) {
  McpParse *p = (McpParse *)ctx;
  McpNode *node;
  char *copy;
  if (p->oom)
    return &MCP_NODE_DUMMY;
  node = (McpNode *)mcp_arena_alloc(p->srv, sizeof(McpNode));
  copy = mcp_arena_strdup(p->srv, utf8, len);
  if (node == NULL || copy == NULL) {
    p->oom = 1;
    return &MCP_NODE_DUMMY;
  }
  node->kind = MCP_VAL_STR;
  node->n = len;
  node->s = copy;
  node->first = NULL;
  return node;
}

static void *mcp_sink_array_new(void *ctx) {
  (void)ctx;
  return &MCP_NODE_ARRAY;
}

static void *mcp_sink_array_push(void *ctx, void *array, void *item) {
  (void)ctx;
  (void)item;
  return array;
}

static void *mcp_sink_array_end(void *ctx, void *array) {
  (void)ctx;
  return array;
}

static void *mcp_sink_object_new(void *ctx) {
  McpParse *p = (McpParse *)ctx;
  McpNode *node;
  if (p->oom)
    return &MCP_NODE_DUMMY;
  node = (McpNode *)mcp_arena_alloc(p->srv, sizeof(McpNode));
  if (node == NULL) {
    p->oom = 1;
    return &MCP_NODE_DUMMY;
  }
  node->kind = MCP_VAL_OBJECT;
  node->n = 0u;
  node->s = NULL;
  node->first = NULL;
  return node;
}

static void *mcp_sink_object_key(void *ctx, void *object, const char *utf8,
                                 size_t len, int *dup) {
  McpParse *p = (McpParse *)ctx;
  McpMember *m;
  char *copy;
  *dup = 0;
  if (p->oom || object == &MCP_NODE_DUMMY)
    return &MCP_MEMBER_DUMMY;
  copy = mcp_arena_strdup(p->srv, utf8, len);
  m = (McpMember *)mcp_arena_alloc(p->srv, sizeof(McpMember));
  if (copy == NULL || m == NULL) {
    p->oom = 1;
    return &MCP_MEMBER_DUMMY;
  }
  if (!mcp_keyset_insert(p, object, copy, len, dup))
    return &MCP_MEMBER_DUMMY;
  if (*dup)
    return &MCP_MEMBER_DUMMY;
  m->key = copy;
  m->key_len = len;
  m->val = NULL;
  m->next = NULL;
  return m;
}

static void *mcp_sink_object_put(void *ctx, void *object, void *key, void *item) {
  McpParse *p = (McpParse *)ctx;
  McpNode *obj = (McpNode *)object;
  McpMember *m = (McpMember *)key;
  if (p->oom || object == &MCP_NODE_DUMMY || key == &MCP_MEMBER_DUMMY)
    return object;
  m->val = (const McpNode *)item;
  m->next = obj->first;
  obj->first = m;
  return object;
}

static void *mcp_sink_object_end(void *ctx, void *object) {
  (void)ctx;
  return object;
}

/* DOM lookup helpers. */
static const McpNode *mcp_obj_find(const McpNode *obj, const char *key,
                                   size_t key_len) {
  const McpMember *m;
  if (obj == NULL || obj->kind != MCP_VAL_OBJECT)
    return NULL;
  for (m = obj->first; m != NULL; m = m->next) {
    if (m->key_len == key_len &&
        (key_len == 0u || memcmp(m->key, key, key_len) == 0))
      return m->val;
  }
  return NULL;
}

static int mcp_str_eq(const McpNode *node, const char *lit, size_t lit_len) {
  if (node == NULL || node->kind != MCP_VAL_STR || node->n != lit_len)
    return 0;
  return lit_len == 0u || memcmp(node->s, lit, lit_len) == 0;
}

/* McpText bounded growable buffer. */
int mcp_text_put(McpText *t, const char *bytes, size_t len) {
  size_t need;
  if (t->over || t->oom)
    return -1;
  if (len == 0u)
    return 0;
  if (len > MCP_RESPONSE_MAX - t->len) {
    free(t->data);
    t->data = NULL;
    t->len = 0u;
    t->cap = 0u;
    t->over = 1;
    return -1;
  }
  need = t->len + len;
  if (need > t->cap) {
    size_t nc = t->cap == 0u ? 1024u : t->cap;
    char *p;
    while (nc < need) {
      if (nc <= MCP_RESPONSE_MAX / 2u)
        nc *= 2u;
      else
        nc = MCP_RESPONSE_MAX;
    }
    p = (char *)realloc(t->data, nc);
    if (p == NULL) {
      free(t->data);
      t->data = NULL;
      t->len = 0u;
      t->cap = 0u;
      t->oom = 1;
      return -1;
    }
    t->data = p;
    t->cap = nc;
  }
  memcpy(t->data + t->len, bytes, len);
  t->len = need;
  return 0;
}

static void mcp_text_free(McpText *t) {
  free(t->data);
  t->data = NULL;
  t->len = 0u;
  t->cap = 0u;
}

/* Compact single-line JSON response writer. */
static void mcp_set_static(McpServer *s, const char *lit, size_t len) {
  s->use_static = 1;
  s->static_resp = lit;
  s->static_len = len;
  s->resp_len = 0u;
}

static void mcp_resp_begin(McpServer *s) {
  if (s->resp_cap > MCP_RESP_RETAIN_MAX) {
    free(s->resp);
    s->resp = NULL;
    s->resp_cap = 0u;
  }
  s->resp_len = 0u;
  s->use_static = 0;
  s->static_resp = NULL;
  s->static_len = 0u;
}

static int mcp_buf_reserve(McpServer *s, size_t extra) {
  size_t need;
  if (s->use_static)
    return 0;
  if (extra > MCP_RESPONSE_MAX - s->resp_len) {
    mcp_set_static(s, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u);
    return 0;
  }
  need = s->resp_len + extra;
  if (need > s->resp_cap) {
    size_t nc = s->resp_cap == 0u ? 1024u : s->resp_cap;
    char *p;
    while (nc < need)
      nc *= 2u;
    p = (char *)realloc(s->resp, nc);
    if (p == NULL) {
      free(s->resp);
      s->resp = NULL;
      s->resp_cap = 0u;
      mcp_set_static(s, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u);
      return 0;
    }
    s->resp = p;
    s->resp_cap = nc;
  }
  return 1;
}

static void mcp_buf_raw(McpServer *s, const char *bytes, size_t len) {
  if (len == 0u)
    return;
  if (!mcp_buf_reserve(s, len))
    return;
  memcpy(s->resp + s->resp_len, bytes, len);
  s->resp_len += len;
}

static void mcp_buf_lit(McpServer *s, const char *lit) {
  mcp_buf_raw(s, lit, strlen(lit));
}

static void mcp_buf_quote(McpServer *s, const char *utf8, size_t len) {
  const char *src = utf8 != NULL ? utf8 : "";
  size_t qlen = json_quoted_len(src, len);
  if (!mcp_buf_reserve(s, qlen))
    return;
  json_quote(src, len, s->resp + s->resp_len);
  s->resp_len += qlen;
}

static void mcp_buf_id(McpServer *s, const McpNode *id_node) {
  if (id_node == NULL) {
    mcp_buf_lit(s, "null");
  } else if (id_node->kind == MCP_VAL_INT) {
    mcp_buf_raw(s, id_node->s, id_node->n);
  } else {
    mcp_buf_quote(s, id_node->s, id_node->n);
  }
}

static void mcp_write_error(McpServer *s, const McpNode *id_node,
                            const char *code_str, const char *msg) {
  mcp_buf_lit(s, "{\"jsonrpc\":\"2.0\",\"id\":");
  mcp_buf_id(s, id_node);
  mcp_buf_lit(s, ",\"error\":{\"code\":");
  mcp_buf_lit(s, code_str);
  mcp_buf_lit(s, ",\"message\":");
  mcp_buf_quote(s, msg, strlen(msg));
  mcp_buf_lit(s, "}}");
}

static void mcp_write_tool_result(McpServer *s, const McpNode *id_node,
                                  const char *text, size_t text_len,
                                  int is_error) {
  mcp_buf_lit(s, "{\"jsonrpc\":\"2.0\",\"id\":");
  mcp_buf_id(s, id_node);
  mcp_buf_lit(s, ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":");
  const char *ok = "}]}}", *fault = "}],\"isError\":true}}";
  if (json_quoted_len(text, text_len) + strlen(is_error ? fault : ok) >
      MCP_RESPONSE_MAX - s->resp_len) {
    text = MCP_OVERFLOW_HINT;
    text_len = sizeof(MCP_OVERFLOW_HINT) - 1u;
    is_error = 1;
  }
  mcp_buf_quote(s, text, text_len);
  mcp_buf_lit(s, is_error ? fault : ok);
}

/* Method handlers. */
static void mcp_do_initialize(McpServer *s, const McpNode *id_node,
                              const McpNode *params) {
  const McpNode *pv;
  const McpNode *caps;
  const McpNode *cinfo;
  const McpNode *cname;
  const McpNode *cver;
  const char *negotiated = MCP_PROTO_VERSIONS[0];
  const char *sver = s->cfg.version != NULL ? s->cfg.version : "0.0.0";
  size_t i;

  if (params == NULL || params->kind != MCP_VAL_OBJECT) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  pv = mcp_obj_find(params, "protocolVersion", 15u);
  caps = mcp_obj_find(params, "capabilities", 12u);
  cinfo = mcp_obj_find(params, "clientInfo", 10u);
  if (pv == NULL || pv->kind != MCP_VAL_STR ||
      caps == NULL || caps->kind != MCP_VAL_OBJECT ||
      cinfo == NULL || cinfo->kind != MCP_VAL_OBJECT) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  cname = mcp_obj_find(cinfo, "name", 4u);
  cver = mcp_obj_find(cinfo, "version", 7u);
  if (cname == NULL || cname->kind != MCP_VAL_STR ||
      cver == NULL || cver->kind != MCP_VAL_STR) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  for (i = 0u; i < MCP_PROTO_VERSION_COUNT; i++) {
    size_t vlen = strlen(MCP_PROTO_VERSIONS[i]);
    if (pv->n == vlen && memcmp(pv->s, MCP_PROTO_VERSIONS[i], vlen) == 0) {
      negotiated = MCP_PROTO_VERSIONS[i];
      break;
    }
  }
  mcp_buf_lit(s, "{\"jsonrpc\":\"2.0\",\"id\":");
  mcp_buf_id(s, id_node);
  mcp_buf_lit(s, ",\"result\":{\"protocolVersion\":");
  mcp_buf_quote(s, negotiated, strlen(negotiated));
  mcp_buf_lit(s, ",\"capabilities\":{\"tools\":{}},\"serverInfo\":{\"name\":\"langc\",\"version\":");
  mcp_buf_quote(s, sver, strlen(sver));
  mcp_buf_lit(s, "}}}");
}

static void mcp_do_ping(McpServer *s, const McpNode *id_node,
                        const McpNode *params) {
  if (params != NULL && params->kind != MCP_VAL_OBJECT) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  mcp_buf_lit(s, "{\"jsonrpc\":\"2.0\",\"id\":");
  mcp_buf_id(s, id_node);
  mcp_buf_lit(s, ",\"result\":{}}");
}

static void mcp_do_tools_list(McpServer *s, const McpNode *id_node,
                              const McpNode *params) {
  size_t i;
  if (params != NULL && params->kind != MCP_VAL_OBJECT) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  mcp_buf_lit(s, "{\"jsonrpc\":\"2.0\",\"id\":");
  mcp_buf_id(s, id_node);
  mcp_buf_lit(s, ",\"result\":{\"tools\":[");
  for (i = 0u; i < MCP_TOOL_COUNT; i++) {
    const McpToolSpec *spec = &MCP_TOOLS[i];
    if (i > 0u)
      mcp_buf_lit(s, ",");
    mcp_buf_lit(s, "{\"name\":");
    mcp_buf_quote(s, spec->name, strlen(spec->name));
    mcp_buf_lit(s, ",\"description\":");
    mcp_buf_quote(s, spec->desc, strlen(spec->desc));
    mcp_buf_lit(s, ",\"inputSchema\":{\"type\":\"object\",\"properties\":{");
    mcp_buf_quote(s, spec->arg, strlen(spec->arg));
    mcp_buf_lit(s, ":{\"type\":\"string\"}");
    if (spec->second) {
      mcp_buf_lit(s, ",");
      mcp_buf_quote(s, spec->second, strlen(spec->second));
      mcp_buf_lit(s, ":{\"type\":\"string\"}");
    }
    mcp_buf_lit(s, "},\"required\":[");
    mcp_buf_quote(s, spec->arg, strlen(spec->arg));
    if (spec->second && !spec->optional) {
      mcp_buf_lit(s, ",");
      mcp_buf_quote(s, spec->second, strlen(spec->second));
    }
    mcp_buf_lit(s, "],\"additionalProperties\":false}}");
  }
  mcp_buf_lit(s, "]}}");
}

static void mcp_do_tools_call(McpServer *s, const McpNode *id_node,
                              const McpNode *params) {
  const McpNode *name_node;
  const McpNode *args_node;
  const McpNode *arg_val = NULL;
  const McpNode *second = NULL;
  const McpToolSpec *spec = NULL;
  int tool_idx = -1;
  size_t i;
  McpText out;
  int rc;

  if (params == NULL || params->kind != MCP_VAL_OBJECT) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  name_node = mcp_obj_find(params, "name", 4u);
  if (name_node == NULL || name_node->kind != MCP_VAL_STR) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  for (i = 0u; i < MCP_TOOL_COUNT; i++) {
    if (mcp_str_eq(name_node, MCP_TOOLS[i].name, strlen(MCP_TOOLS[i].name))) {
      tool_idx = (int)i;
      spec = &MCP_TOOLS[i];
      break;
    }
  }
  if (spec == NULL) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  args_node = mcp_obj_find(params, "arguments", 9u);
  if (args_node != NULL) {
    const McpMember *m;
    if (args_node->kind != MCP_VAL_OBJECT) {
      mcp_write_error(s, id_node, "-32602", "Invalid params");
      return;
    }
    for (m = args_node->first; m != NULL; m = m->next) {
      if (m->key_len == strlen(spec->arg) && !memcmp(m->key, spec->arg, m->key_len))
        arg_val = m->val;
      else if (spec->second && m->key_len == strlen(spec->second) &&
               !memcmp(m->key, spec->second, m->key_len))
        second = m->val;
      else {
        mcp_write_error(s, id_node, "-32602", "Invalid params");
        return;
      }
    }
  }
  if (!arg_val || arg_val->kind != MCP_VAL_STR ||
      (second && second->kind != MCP_VAL_STR) ||
      (spec->second && !spec->optional && !second)) {
    mcp_write_error(s, id_node, "-32602", "Invalid params");
    return;
  }
  out.data = NULL;
  out.len = 0u;
  out.cap = 0u;
  out.over = 0;
  out.oom = 0;
  if (s->cfg.tool != NULL) {
    /* Reserve the envelope and fixed-size receipt before any mutation. */
    if (tool_idx == MCP_TOOL_ADD || tool_idx == MCP_TOOL_RENAME) {
      size_t id_len = id_node->kind == MCP_VAL_INT ? id_node->n :
                      json_quoted_len(id_node->s, id_node->n);
      if (!mcp_buf_reserve(s, id_len + 1024u)) return;
    }
    rc = s->cfg.tool(s->cfg.tool_ctx, tool_idx, arg_val->s, arg_val->n,
                     second ? second->s : NULL, second ? second->n : 0u, &out);
  } else {
    (void)mcp_text_put(&out, MCP_NO_TOOL_HINT, sizeof(MCP_NO_TOOL_HINT) - 1u);
    rc = 1;
  }
  if (out.oom) {
    mcp_text_free(&out);
    mcp_set_static(s, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u);
    return;
  }
  if (out.over) {
    mcp_text_free(&out);
    mcp_write_tool_result(s, id_node, MCP_OVERFLOW_HINT,
                          sizeof(MCP_OVERFLOW_HINT) - 1u, 1);
    return;
  }
  if (!mcp_utf8_valid(out.data != NULL ? out.data : "", out.len)) {
    mcp_text_free(&out);
    mcp_write_tool_result(s, id_node, MCP_BAD_UTF8_HINT,
                          sizeof(MCP_BAD_UTF8_HINT) - 1u, 1);
    return;
  }
  mcp_write_tool_result(s, id_node, out.data != NULL ? out.data : "",
                        out.len, rc != 0);
  mcp_text_free(&out);
}

/* Public server lifecycle and protocol step. */
void mcp_server_init(McpServer *s, const McpConfig *cfg) {
  memset(s, 0, sizeof(*s));
  if (cfg != NULL)
    s->cfg = *cfg;
}

void mcp_server_free(McpServer *s) {
  mcp_arena_reset(s);
  free(s->resp);
  s->resp = NULL;
  s->resp_len = 0u;
  s->resp_cap = 0u;
  s->static_resp = NULL;
  s->static_len = 0u;
  s->use_static = 0;
}

int mcp_handle(McpServer *s, const char *line, size_t len) {
  McpParse p;
  JsonSink sink;
  JsonError err;
  char *scratch;
  const McpNode *root;
  const McpNode *id_node;
  const McpNode *rpc_node;
  const McpNode *method_node;
  const McpNode *params_node;
  int has_resp = 1;

  mcp_resp_begin(s);

  if (len > MCP_LINE_MAX) {
    mcp_set_static(s, MCP_ERR_INVALID_REQ, sizeof(MCP_ERR_INVALID_REQ) - 1u);
    return 1;
  }
  if (len == 0u || !mcp_utf8_valid(line, len)) {
    mcp_set_static(s, MCP_ERR_PARSE, sizeof(MCP_ERR_PARSE) - 1u);
    return 1;
  }

  p.srv = s;
  p.keys = NULL;
  p.key_cap = 0u;
  p.key_used = 0u;
  p.oom = 0;

  scratch = (char *)mcp_arena_alloc(s, len);
  if (scratch == NULL) {
    mcp_arena_reset(s);
    mcp_set_static(s, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u);
    return 1;
  }

  sink.ctx = &p;
  sink.null_value = mcp_sink_null;
  sink.bool_value = mcp_sink_bool;
  sink.int_value = mcp_sink_int;
  sink.decimal_value = mcp_sink_decimal;
  sink.text_value = mcp_sink_text;
  sink.array_new = mcp_sink_array_new;
  sink.array_push = mcp_sink_array_push;
  sink.array_end = mcp_sink_array_end;
  sink.object_new = mcp_sink_object_new;
  sink.object_key = mcp_sink_object_key;
  sink.object_put = mcp_sink_object_put;
  sink.object_end = mcp_sink_object_end;

  root = (const McpNode *)json_parse(line, len, scratch, &sink, &err);
  if (p.oom) {
    mcp_set_static(s, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u);
    mcp_arena_reset(s);
    return 1;
  }
  if (root == NULL) {
    mcp_set_static(s, MCP_ERR_PARSE, sizeof(MCP_ERR_PARSE) - 1u);
    mcp_arena_reset(s);
    return 1;
  }
  if (root->kind != MCP_VAL_OBJECT) {
    mcp_set_static(s, MCP_ERR_INVALID_REQ, sizeof(MCP_ERR_INVALID_REQ) - 1u);
    mcp_arena_reset(s);
    return 1;
  }

  id_node = mcp_obj_find(root, "id", 2u);
  if (id_node != NULL &&
      id_node->kind != MCP_VAL_STR && id_node->kind != MCP_VAL_INT) {
    mcp_set_static(s, MCP_ERR_INVALID_REQ, sizeof(MCP_ERR_INVALID_REQ) - 1u);
    mcp_arena_reset(s);
    return 1;
  }

  rpc_node = mcp_obj_find(root, "jsonrpc", 7u);
  if (!mcp_str_eq(rpc_node, "2.0", 3u)) {
    mcp_write_error(s, id_node, "-32600", "Invalid Request");
    mcp_arena_reset(s);
    return 1;
  }

  method_node = mcp_obj_find(root, "method", 6u);
  if (method_node == NULL || method_node->kind != MCP_VAL_STR) {
    mcp_write_error(s, id_node, "-32600", "Invalid Request");
    mcp_arena_reset(s);
    return 1;
  }

  if (id_node == NULL) {
    has_resp = 0;
  } else {
    params_node = mcp_obj_find(root, "params", 6u);
    if (mcp_str_eq(method_node, "initialize", 10u)) {
      mcp_do_initialize(s, id_node, params_node);
    } else if (mcp_str_eq(method_node, "ping", 4u)) {
      mcp_do_ping(s, id_node, params_node);
    } else if (mcp_str_eq(method_node, "tools/list", 10u)) {
      mcp_do_tools_list(s, id_node, params_node);
    } else if (mcp_str_eq(method_node, "tools/call", 10u)) {
      mcp_do_tools_call(s, id_node, params_node);
    } else {
      mcp_write_error(s, id_node, "-32601", "Method not found");
    }
  }

  mcp_arena_reset(s);
  return has_resp;
}

static int mcp_write_out(FILE *out, const char *data, size_t len) {
  if (len > 0u && fwrite(data, 1u, len, out) != len)
    return -1;
  if (fputc('\n', out) == EOF)
    return -1;
  if (fflush(out) != 0 || ferror(out))
    return -1;
  return 0;
}

int mcp_serve(McpServer *s, FILE *in, FILE *out) {
  char *line = NULL;
  size_t cap = 0u;
  int status = 0;

  for (;;) {
    size_t len = 0u;
    int over = 0;
    int line_oom = 0;
    int saw_lf = 0;
    int eof = 0;

    for (;;) {
      int ch = fgetc(in);
      if (ch == EOF) {
        eof = 1;
        break;
      }
      if (ch == '\n') {
        saw_lf = 1;
        break;
      }
      if (over || line_oom)
        continue;
      if (len >= MCP_LINE_MAX) {
        free(line);
        line = NULL;
        cap = 0u;
        over = 1;
        continue;
      }
      if (len >= cap) {
        size_t nc = cap == 0u ? 4096u : cap * 2u;
        char *p;
        if (nc > MCP_LINE_MAX)
          nc = MCP_LINE_MAX;
        p = (char *)realloc(line, nc);
        if (p == NULL) {
          free(line);
          line = NULL;
          cap = 0u;
          line_oom = 1;
          continue;
        }
        line = p;
        cap = nc;
      }
      line[len++] = (char)(unsigned char)ch;
    }

    if (eof && ferror(in)) {
      status = 2;
      break;
    }
    if (eof && len == 0u && !over && !line_oom && !saw_lf)
      break;

    if (line_oom) {
      if (mcp_write_out(out, MCP_ERR_INTERNAL, sizeof(MCP_ERR_INTERNAL) - 1u) != 0) {
        status = 2;
        break;
      }
    } else if (over) {
      if (mcp_write_out(out, MCP_ERR_INVALID_REQ, sizeof(MCP_ERR_INVALID_REQ) - 1u) != 0) {
        status = 2;
        break;
      }
    } else {
      if (saw_lf && len > 0u && line[len - 1u] == '\r')
        len--;
      if (mcp_handle(s, line != NULL ? line : "", len)) {
        if (mcp_write_out(out, mcp_resp_data(s), mcp_resp_len(s)) != 0) {
          status = 2;
          break;
        }
      }
    }

    if (cap > MCP_LINE_RETAIN_MAX) {
      free(line);
      line = NULL;
      cap = 0u;
    }
    if (eof)
      break;
  }

  free(line);
  return status;
}

const char *mcp_resp_data(const McpServer *s) {
  if (s->use_static)
    return s->static_resp;
  return s->resp != NULL ? s->resp : "";
}

size_t mcp_resp_len(const McpServer *s) {
  if (s->use_static)
    return s->static_len;
  return s->resp_len;
}

size_t mcp_arena_live(const McpServer *s) {
  return s->arena_live;
}

size_t mcp_arena_peak(const McpServer *s) {
  return s->arena_peak;
}

size_t mcp_resp_cap(const McpServer *s) {
  return s->resp_cap;
}
