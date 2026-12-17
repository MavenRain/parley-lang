/* HTTP/1.1 on one pair of local streams. No sockets or provider access.
   Consume a known frame before replying. End the stream on framing errors. */
#define _DARWIN_C_SOURCE 1
#include "serve.h"
#include "front/front.h"

#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define HEADER_LIMIT 8192u
#define DRAIN_LIMIT (2 * SOURCE_MAX_BYTES)

typedef struct {
  const char *path, *proof;
  size_t length;
  int post, json, close;
} Frame;

static int token(const char *s) {
  if (!*s) return 0;
  for (; *s; ++s)
    if (!(*s >= 'A' && *s <= 'Z') && !(*s >= 'a' && *s <= 'z') &&
        !(*s >= '0' && *s <= '9') && !strchr("!#$%&'*+-.^_\x60|~", *s)) return 0;
  return 1;
}

/* Keep large decimal values distinct from malformed lengths. */
static int content_length(const char *s, size_t *n) {
  if (!*s) return 0;
  *n = 0;
  for (; *s; ++s) {
    if (*s < '0' || *s > '9') return 0;
    if (*n <= DRAIN_LIMIT) *n = 10 * *n + (size_t)(*s - '0');
  }
  return 1;
}

static int fields(char *s, Frame *f) {
  char *end = strstr(s, "\r\n");
  if (!end) return 0;
  *end = 0;
  char *path = strchr(s, ' ');
  if (!path) return 0;
  *path++ = 0;
  char *version = strchr(path, ' ');
  if (!version || strcmp(version, " HTTP/1.1") || !token(s) || *path != '/') return 0;
  *version = 0;
  if (strchr(path, '\t')) return 0;
  f->post = !strcmp(s, "POST");
  f->path = path;

  int host = 0, length = 0, type = 0, connection = 0;
  for (s = end + 2; *s != '\r'; s = end + 2) {
    end = strstr(s, "\r\n");
    if (!end) return 0;
    *end = 0;
    char *v = strchr(s, ':');
    if (!v) return 0;
    *v++ = 0;
    if (!token(s)) return 0;
    while (*v == ' ' || *v == '\t') ++v;
    char *tail = end;
    while (tail > v && (tail[-1] == ' ' || tail[-1] == '\t')) *--tail = 0;
    if (!strcasecmp(s, "Host")) {
      if (host++ || strcasecmp(v, "parley.invalid")) return 0;
    } else if (!strcasecmp(s, "Content-Length")) {
      if (length++ || !content_length(v, &f->length)) return 0;
    } else if (!strcasecmp(s, "Content-Type")) {
      if (type++) return 0;
      f->json = !strcasecmp(v, "application/json");
    } else if (!strcasecmp(s, "PAYMENT-SIGNATURE")) {
      if (f->proof) return 0;
      f->proof = v;
    } else if (!strcasecmp(s, "Connection")) {
      if (connection++) return 0;
      if (!strcasecmp(v, "close")) f->close = 1;
      else if (strcasecmp(v, "keep-alive")) return 0;
    } else if (!strcasecmp(s, "Transfer-Encoding") || !strcasecmp(s, "Content-Encoding") ||
               !strcasecmp(s, "Expect") || !strcasecmp(s, "Upgrade")) return 0;
  }
  return host && length;
}

/* Zero is clean EOF, -1 is an input failure, 200 means a complete head. */
static int header(FILE *in, char *buf, Frame *frame) {
  for (size_t n = 0; n < HEADER_LIMIT; ++n) {
    int c = fgetc(in);
    if (c == EOF) return ferror(in) ? -1 : n ? 400 : 0;
    if (n && buf[n-1] == '\r' && c != '\n') return 400;
    if (c == '\n') {
      if (!n || buf[n-1] != '\r') return 400;
    } else if ((c < 32 && c != '\t' && c != '\r') || c > 126) return 400;
    buf[n] = (char)c;
    if (n >= 3 && !memcmp(buf + n - 3, "\r\n\r\n", 4)) {
      buf[n + 1] = 0;
      return fields(buf, frame) ? 200 : 400;
    }
  }
  return 431;
}

static const char *reason(int status) {
  switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 402: return "Payment Required";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 422: return "Unprocessable Content";
    case 431: return "Request Header Fields Too Large";
    default: return "Internal Server Error";
  }
}

static int respond(FILE *out, int status, const ServeReply *r, int close) {
  size_t n = strlen(r->body);
  if (!n || n > SERVE_RESULT_MAX ||
      fprintf(out, "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\n"
              "Content-Length: %zu\r\nCache-Control: no-store\r\n",
              status, reason(status), n) < 0) return 0;
  if (status == 200 || status == 402) {
    if (!*r->payment || fprintf(out, "%s: %s\r\n", status == 200 ?
        "PAYMENT-RESPONSE" : "PAYMENT-REQUIRED", r->payment) < 0) return 0;
  }
  if (close && fputs("Connection: close\r\n", out) == EOF) return 0;
  if (status == 405 && fputs("Allow: POST\r\n", out) == EOF) return 0;
  return fputs("\r\n", out) != EOF && fwrite(r->body, 1, n, out) == n &&
         !fflush(out) && !ferror(out);
}

static int step(FILE *in, const char *db, int fixture, ServeReply *reply, int *close) {
  char buf[HEADER_LIMIT + 1];
  Frame frame = {0};
  int rc = header(in, buf, &frame);
  *close = 1;
  if (rc <= 0) return rc;
  if (rc == 431) return serve_error(reply, 431, "HEADER_LIMIT");
  if (rc != 200) return serve_error(reply, 400, "BAD_REQUEST");
  if (frame.length > DRAIN_LIMIT) return serve_error(reply, 413, "BODY_LIMIT");

  size_t n = frame.length;
  char *body = n <= SOURCE_MAX_BYTES ? malloc(n + 1) : NULL;
  if (!body && n <= SOURCE_MAX_BYTES) return serve_error(reply, 500, "IO");
  char discard[4096];
  size_t at = 0;
  while (at < n) {
    size_t more = n - at;
    if (!body && more > sizeof discard) more = sizeof discard;
    if (fread(body ? body + at : discard, 1, more, in) != more) {
      free(body);
      return ferror(in) ? -1 : serve_error(reply, 400, "BAD_REQUEST");
    }
    at += more;
  }
  *close = frame.close;
  if (!body) return serve_error(reply, 413, "BODY_LIMIT");
  if (!frame.post) rc = serve_error(reply, 405, "METHOD");
  else if (!frame.json) rc = serve_error(reply, 415, "MEDIA_TYPE");
  else rc = serve_request(db, fixture, frame.path, frame.proof, body, n, reply);
  free(body);
  return rc;
}

int serve_run(const char *db_path, int fixture, FILE *in, FILE *out) {
  ServeReply *reply = malloc(sizeof *reply);
  if (!reply) return 2;
  int close, rc = 0;
  do {
    reply->payment[0] = reply->body[0] = 0;
    int status = step(in, db_path, fixture, reply, &close);
    if (!status) break;
    if (status < 0 || !respond(out, status, reply, close)) {
      rc = 2;
      break;
    }
  } while (!close);
  free(reply);
  return rc;
}
