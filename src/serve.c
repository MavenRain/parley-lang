/* A local, read-only x402 v2 fixture. Only an exact test payload can
   select an operation. No signer, facilitator, account or network. */
#define _DARWIN_C_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include "serve.h"

#include <openssl/evp.h>
#include <stdlib.h>
#include <string.h>

#include "db/db.h"
#include "front/front.h"
#include "front/json.h"
#include "front/text.h"

typedef enum { CHECK, FIND, BOUNDS } Operation;
typedef struct {
  Operation op;
  const char *path;
  unsigned cents;
} Offer;

static const Offer offers[] = {
  {CHECK, "/v1/check", 2}, {FIND, "/v1/find", 1}, {BOUNDS, "/v1/bounds", 3}
};

/* Only a flat record of strings can reach the compiler. Copy decoded
   values once. A key can bind one of three slots and cannot be repeated. */
typedef struct {
  char *source, *name, *signature;
  char *next, *end;
  int object, invalid;
} Form;

static void *reject(void *ctx) {
  ((Form *)ctx)->invalid = 1;
  return ctx;
}

static void *reject_bool(void *ctx, int b) {
  (void)b;
  return reject(ctx);
}

static void *reject_number(void *ctx, const char *s, size_t n) {
  (void)s;
  (void)n;
  return reject(ctx);
}

static void *reject_item(void *ctx, void *a, void *b) {
  (void)a;
  (void)b;
  return reject(ctx);
}

static void *finish(void *ctx, void *value) {
  (void)ctx;
  return value;
}

static void *object(void *ctx) {
  Form *f = ctx;
  if (f->object) return reject(ctx);
  f->object = 1;
  return ctx;
}

static void *key(void *ctx, void *obj, const char *s, size_t n, int *dup) {
  Form *f = ctx;
  (void)obj;
  char **field = NULL;
  if (n == 6 && !memcmp(s, "source", n)) field = &f->source;
  if (n == 4 && !memcmp(s, "name", n)) field = &f->name;
  if (n == 9 && !memcmp(s, "signature", n)) field = &f->signature;
  if (!field) return reject(ctx);
  *dup = *field != NULL;
  return field;
}

static void *string(void *ctx, const char *s, size_t n) {
  Form *f = ctx;
  if (n >= (size_t)(f->end - f->next) || memchr(s, 0, n)) return reject(ctx);
  char *value = f->next;
  memcpy(value, s, n);
  value[n] = 0;
  f->next += n + 1;
  return value;
}

static void *put(void *ctx, void *obj, void *slot, void *value) {
  if (!((Form *)ctx)->invalid) *(char **)slot = value;
  return obj;
}

static int parse(Form *f, Operation op, const char *body, size_t n, char *storage) {
  JsonSink sink = {f, reject, reject_bool, reject_number, reject_number, string,
                   reject, reject_item, finish, object, key, put, finish};
  JsonError error;
  f->next = storage + n;
  f->end = f->next + n + 1;
  if (!utf8_valid(body, n) || !json_parse(body, n, storage, &sink, &error) ||
      f->invalid || !f->object) return 0;
  switch (op) {
    case CHECK: return f->source && !f->name && !f->signature;
    case BOUNDS: return f->source && f->name && *f->name && !f->signature;
    case FIND: return !f->source && !f->name && f->signature && *f->signature;
  }
  return 0;
}

int serve_error(ServeReply *reply, int status, const char *code) {
  /* Only internal diagnostic codes may be reflected here. */
  int n = snprintf(reply->body, sizeof reply->body, "{\"error\":\"%s\"}\n", code);
  if (n < 0 || n > (int)SERVE_RESULT_MAX) {
    strcpy(reply->body, "{\"error\":\"IO\"}\n");
    return 500;
  }
  return status;
}

#define NETWORK "parley:offline"
#define RESOURCE "{\"url\":\"http://parley.invalid%s\",\"mimeType\":\"application/json\"}"
#define TERMS "{\"scheme\":\"parley-fixture\",\"network\":\"" NETWORK "\"," \
              "\"amount\":\"%u\",\"asset\":\"TEST_CENT\",\"payTo\":\"PLACEHOLDER_PAYEE\"," \
              "\"maxTimeoutSeconds\":30,\"extra\":{\"fixture\":true,\"display\":\"USD 0.%02u\"}}"

/* Encode only fixed, bounded values. Never decode a client credential.
   The fixture has exactly one accepted byte string for each offer. */
static int encoded(char *out, size_t cap, const char *json, int len) {
  if (len <= 0 || (size_t)len >= 700 || 4 * (((size_t)len + 2) / 3) >= cap) return 0;
  return EVP_EncodeBlock((unsigned char *)out, (const unsigned char *)json, len) ==
         4 * ((len + 2) / 3);
}

static int authorize(const Offer *o, int enabled, const char *proof, ServeReply *r) {
  char json[700];
  const char *reason = "PAYMENT_REQUIRED";
  if (proof && !enabled) reason = "FIXTURE_DISABLED";
  if (proof && enabled) {
    int n = snprintf(json, sizeof json, "{\"x402Version\":2,\"resource\":" RESOURCE
                     ",\"accepted\":" TERMS ",\"payload\":{\"proof\":\"offline\"}}",
                     o->path, o->cents, o->cents);
    if (!encoded(r->payment, sizeof r->payment, json, n)) return serve_error(r, 500, "IO");
    if (!strcmp(proof, r->payment)) return 200;
    reason = "INVALID_FIXTURE";
  }
  int n = snprintf(r->body, sizeof r->body,
                   "{\"x402Version\":2,\"error\":\"%s\",\"resource\":" RESOURCE
                   ",\"accepts\":[" TERMS "]}", reason, o->path, o->cents, o->cents);
  if (!encoded(r->payment, sizeof r->payment, r->body, n)) return serve_error(r, 500, "IO");
  r->body[n] = '\n';
  r->body[n + 1] = 0;
  return 402;
}

/* Keep all output private until the whole operation and the stream close
   succeed. The graph produces LF-delimited objects. Wrap them in one list
   only after the snapshot closes. Leave room to detect a truncated write. */
static int execute(const Offer *o, const Form *f, const char *db, ServeReply *r) {
  static const char prefix[] = "{\"matches\":[";
  static const char suffix[] = "]}\n";
  int find = o->op == FIND;
  if (find && !db) return serve_error(r, 422, "DB_REQUIRED");
  size_t offset = find ? sizeof prefix - 1 : 0;
  char *data = r->body + offset;
  FILE *out = fmemopen(data, sizeof r->body - offset, "w");
  if (!out) return serve_error(r, 500, "IO");
  const char *error = find ? db_tool(db, "find", f->signature, NULL, out)
                           : serve_source(f->source, f->name, out);
  int failed = fflush(out) || ferror(out);
  long end = ftell(out);
  if (fclose(out)) failed = 1;
  if (failed || end < 0 || (size_t)end > SERVE_RESULT_MAX - offset)
    return serve_error(r, 500, "RESULT_LIMIT");
  size_t n = (size_t)end;
  if (error) {
    if (!strcmp(error, "IO") || !strcmp(error, "OOM") || !strcmp(error, "INTERNAL"))
      return serve_error(r, 500, "IO");
    if (o->op != CHECK) return serve_error(r, 422, error);
    return n ? 422 : serve_error(r, 500, "IO");
  }
  if (find) {
    if (n && data[n-1] != '\n') return serve_error(r, 500, "IO");
    if (n) --n;
    if (offset + n + sizeof suffix - 1 > SERVE_RESULT_MAX)
      return serve_error(r, 500, "RESULT_LIMIT");
    memcpy(r->body, prefix, offset);
    for (size_t i = 0; i < n; ++i) if (data[i] == '\n') data[i] = ',';
    memcpy(data + n, suffix, sizeof suffix);
  }
  char json[700];
  int len = snprintf(json, sizeof json, "{\"success\":true,\"transaction\":\"fixture:%s\","
                     "\"network\":\"" NETWORK "\"}", o->path + sizeof "/v1/" - 1);
  if (!encoded(r->payment, sizeof r->payment, json, len)) return serve_error(r, 500, "IO");
  return 200;
}

int serve_request(const char *db_path, int fixture, const char *path, const char *proof,
                  const char *body, size_t len, ServeReply *reply) {
  const Offer *offer = NULL;
  for (size_t i = 0; i < sizeof offers / sizeof offers[0]; ++i)
    if (!strcmp(path, offers[i].path)) offer = &offers[i];
  if (!offer) return serve_error(reply, 404, "NOT_FOUND");
  if (len > SOURCE_MAX_BYTES) return serve_error(reply, 413, "BODY_LIMIT");
  char *storage = malloc(2 * len + 1);
  if (!storage) return serve_error(reply, 500, "IO");
  Form form = {0};
  int rc;
  if (!parse(&form, offer->op, body, len, storage)) rc = serve_error(reply, 400, "BAD_REQUEST");
  else {
    rc = authorize(offer, fixture, proof, reply);
    if (rc == 200) rc = execute(offer, &form, db_path, reply);
  }
  free(storage);
  return rc;
}
