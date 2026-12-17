/* An independent pipe client. Read one complete HTTP response before sending
   the next request. Compare the same inputs with ordinary CLI commands. */
#define _DARWIN_C_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <signal.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "front/json.h"
#include "front/text.h"
#include "s11/vectors.h"

#define COUNT(a) (sizeof (a) / sizeof (a)[0])
#define REQUIRE(test) verify(!!(test), #test, __LINE__)
#define RUN(status, ...) run(status, (char *const[]){"langc", __VA_ARGS__, NULL})
#define HOST "Host: parley.invalid\r\n"
#define MEDIA "Content-Type: application/json\r\n"
#define POST "POST /v1/check HTTP/1.1\r\n"
static unsigned checks, replies, commands, quotes, successes, refusals;
static char dir[] = "build/service.XXXXXX";
static FILE *input, *output;
static pid_t child;
static char response[RESULT_CAP + 1], cli[2 * BODY_CAP + 1];
static char required[ROUTES][1024], proof[ROUTES][1024], settled[ROUTES][512];
static char wrong_price[ROUTES][1024];

static void verify(int ok, const char *test, int line) {
  ++checks;
  if (!ok) {
    fprintf(stderr, "servetool line %d in %s after %u replies: %s\n", line, dir, replies, test);
    exit(1);
  }
}

static void wait_for(pid_t pid, int expected) {
  int status;
  pid_t result;
  do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
  REQUIRE(result == pid && WIFEXITED(status) && WEXITSTATUS(status) == expected);
}

static void file(const char *name, const char *data) {
  FILE *f = fopen(name, "wb");
  REQUIRE(f && fputs(data, f) >= 0 && !fclose(f));
}

static char *load(const char *name) {
  FILE *f = fopen(name, "rb");
  REQUIRE(f && !fseek(f, 0, SEEK_END));
  long n = ftell(f);
  REQUIRE(n >= 0 && n < 4 * (long)BODY_CAP && !fseek(f, 0, SEEK_SET));
  char *data = malloc((size_t)n + 1);
  REQUIRE(data && fread(data, 1, (size_t)n, f) == (size_t)n && !fclose(f));
  data[n] = 0;
  REQUIRE(strlen(data) == (size_t)n);
  return data;
}

static void run(int expected, char *const argv[]) {
  pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (!pid) {
    if (!freopen("cli.out", "wb", stdout) || !freopen("cli.err", "wb", stderr) ||
        !freopen("cli.in", "rb", stdin)) _exit(126);
    execv("../langc", argv);
    _exit(127);
  }
  wait_for(pid, expected);
  ++commands;
  char *data = load("cli.out");
  REQUIRE(strlen(data) < sizeof cli);
  strcpy(cli, data);
  free(data);
  if (!expected) {
    char *err = load("cli.err");
    REQUIRE(!*err);
    free(err);
  }
}

static void start(int fixture, const char *db) {
  int in[2], out[2];
  REQUIRE(!pipe(in) && !pipe(out));
  child = fork();
  REQUIRE(child >= 0);
  if (!child) {
    if (dup2(in[0], 0) < 0 || dup2(out[1], 1) < 0 ||
        !freopen("server.err", "ab", stderr)) _exit(126);
    close(in[0]); close(in[1]); close(out[0]); close(out[1]);
    if (setenv("PARLEY_PRICE", "999", 1) || setenv("PARLEY_PAYEE", "ignored", 1) ||
        setenv("PARLEY_FIXTURE", "yes", 1)) _exit(126);
    const char *arg = fixture ? "--fixture" : NULL;
    if (db) execl("../langc", "langc", "--db", db, "serve", arg, (char *)NULL);
    else execl("../langc", "langc", "serve", arg, (char *)NULL);
    _exit(127);
  }
  close(in[0]); close(out[1]);
  input = fdopen(in[1], "wb");
  output = fdopen(out[0], "rb");
  REQUIRE(input && output);
  REQUIRE(!fcntl(fileno(input), F_SETFD, FD_CLOEXEC));
  REQUIRE(!fcntl(fileno(output), F_SETFD, FD_CLOEXEC));
}

static void finish(int status) {
  if (input) REQUIRE(!fclose(input));
  if (output) {
    REQUIRE(fgetc(output) == EOF && feof(output) && !ferror(output));
    REQUIRE(!fclose(output));
  }
  wait_for(child, status);
  char *err = load("server.err");
  REQUIRE(!*err);
  free(err);
}

static void encode(char *out, const char *s) {
  size_t n = strlen(s);
  REQUIRE(n <= 700);
  REQUIRE(EVP_EncodeBlock((unsigned char *)out, (const unsigned char *)s, (int)n)
          == (int)(4 * ((n + 2) / 3)));
}

static void examples(void) {
  for (int i = 0; i < ROUTES; ++i) {
    char resource[160], offer[320], payload[700], receipt[200];
    snprintf(resource, sizeof resource, "{\"url\":\"" ORIGIN "/v1/%s\","
             "\"mimeType\":\"application/json\"}", vector[i].name);
    snprintf(offer, sizeof offer, "{\"scheme\":\"parley-fixture\",\"network\":\"parley:offline\","
             "\"amount\":\"%s\",\"asset\":\"TEST_CENT\",\"payTo\":\"PLACEHOLDER_PAYEE\","
             "\"maxTimeoutSeconds\":30,\"extra\":{\"fixture\":true,\"display\":\"USD 0.0%s\"}}",
             vector[i].cents, vector[i].cents);
    snprintf(required[i], sizeof required[i], "{\"x402Version\":2,\"error\":\"PAYMENT_REQUIRED\","
             "\"resource\":%s,\"accepts\":[%s]}\n", resource, offer);
    snprintf(payload, sizeof payload, "{\"x402Version\":2,\"resource\":%s,\"accepted\":%s,"
             "\"payload\":{\"proof\":\"offline\"}}", resource, offer);
    encode(proof[i], payload);
    char *amount = strstr(payload, "\"amount\":\"");
    REQUIRE(amount);
    amount[strlen("\"amount\":\"")] = '0';
    encode(wrong_price[i], payload);
    snprintf(receipt, sizeof receipt, "{\"success\":true,\"transaction\":\"fixture:%s\","
             "\"network\":\"parley:offline\"}", vector[i].name);
    encode(settled[i], receipt);
  }
}

/* quote_error selects a 402. A negative route never gets a receipt. */
static void receive(int code, int route, const char *quote_error, int closing,
                    const char *want) {
  char line[HEAD_CAP + 1], encoded[1024], offer[704];
  size_t n = 0, head = 0;
  unsigned type = 0, length = 0, payment = 0, receipt = 0, close = 0, allow = 0, cache = 0;
  int got = 0;
  REQUIRE(fgets(line, sizeof line, output) != NULL);
  REQUIRE(sscanf(line, "HTTP/1.1 %d ", &got) == 1 && got == code && strstr(line, "\r\n"));
  if (code == 402) {
    REQUIRE(!strcmp(line, "HTTP/1.1 402 Payment Required\r\n") && quote_error && route >= 0);
    const char *suffix = strstr(required[route], ",\"resource\":");
    REQUIRE(suffix && strlen(suffix) < 600);
    snprintf(offer, sizeof offer, "{\"x402Version\":2,\"error\":\"%s\"%s", quote_error, suffix);
    want = offer;
    offer[strlen(offer) - 1] = 0;
    encode(encoded, offer);
    strcat(offer, "\n");
  }
  for (;;) {
    REQUIRE(fgets(line, sizeof line, output) != NULL);
    head += strlen(line);
    REQUIRE(head <= HEAD_CAP && strstr(line, "\r\n"));
    if (!strcmp(line, "\r\n")) break;
    line[strlen(line) - 2] = 0;
    if (!strcmp(line, "Content-Type: application/json")) ++type;
    else if (!strncmp(line, "Content-Length: ", 16)) {
      char tail;
      REQUIRE(sscanf(line + 16, "%zu%c", &n, &tail) == 1 && n && n <= RESULT_CAP);
      ++length;
    } else if (!strncmp(line, "PAYMENT-REQUIRED: ", 18)) {
      REQUIRE(code == 402 && !strcmp(line + 18, encoded));
      ++payment;
    } else if (!strncmp(line, "PAYMENT-RESPONSE: ", 18)) {
      REQUIRE(code == 200 && route >= 0 && !strcmp(line + 18, settled[route]));
      ++receipt;
    } else if (!strcmp(line, "Connection: close")) ++close;
    else if (!strcmp(line, "Allow: POST")) ++allow;
    else if (!strcmp(line, "Cache-Control: no-store")) ++cache;
    else REQUIRE(0);
  }
  REQUIRE(cache == 1);
  REQUIRE(type == 1 && length == 1 && close == (unsigned)closing && allow == (code == 405));
  REQUIRE(payment == (code == 402) && receipt == (code == 200));
  REQUIRE(fread(response, 1, n, output) == n);
  response[n] = 0;
  REQUIRE(strlen(response) == n && response[n-1] == '\n');
  if (want && strcmp(response, want)) fprintf(stderr, "Unexpected reply: %.240s\n", response);
  REQUIRE(!want || !strcmp(response, want));
  ++replies;
  if (code == 200) ++successes;
  else if (code == 402) ++quotes;
  else ++refusals;
}

static void send_bytes(const char *body, size_t len) {
  REQUIRE(fwrite(body, 1, len, input) == len && !fflush(input));
}

static void request(int route, const char *body, const char *credential, int code,
                    const char *want) {
  alarm(60);
  REQUIRE(fprintf(input, "POST /v1/%s HTTP/1.1\r\n" HOST MEDIA
                  "Content-Length: %zu\r\n", vector[route].name, strlen(body)) > 0);
  if (credential) REQUIRE(fprintf(input, "PAYMENT-SIGNATURE: %s\r\n", credential) > 0);
  REQUIRE(fputs("\r\n", input) >= 0);
  send_bytes(body, strlen(body));
  receive(code, route, code == 402 ? want : NULL, 0, code == 402 ? NULL : want);
}

static void matrix(int fixture) {
  start(fixture, "graph.db");
  for (int route = 0; route < ROUTES; ++route) {
    const char *body = vector[route].request;
    request(route, body, NULL, 402, "PAYMENT_REQUIRED");
    const char *reject = fixture ? "INVALID_FIXTURE" : "FIXTURE_DISABLED";
    request(route, body, "not-base64", 402, reject);
    request(route, body, wrong_price[route], 402, reject);
    for (int p = 0; p < ROUTES; ++p) {
      int ok = fixture && p == route;
      request(route, body, proof[p], ok ? 200 : 402, ok ? vector[route].result : reject);
    }
    /* No implicit credit, even immediately after a success. */
    request(route, body, NULL, 402, "PAYMENT_REQUIRED");
  }
  finish(0);
}

static char *program(const char *path, const char *name) {
  char *source = load(path);
  size_t len = strlen(source), size = json_quoted_len(source, len);
  char *body = malloc(size + 256);
  REQUIRE(body && (!name || strlen(name) < 128));
  strcpy(body, "{\"source\":");
  json_quote(source, len, body + 10);
  if (name) sprintf(body + 10 + size, ",\"name\":\"%s\"}", name);
  else strcpy(body + 10 + size, "}");
  free(source);
  return body;
}

static void check_program(const char *path, const char *refusal) {
  RUN(refusal ? 1 : 0, "check", "--json", (char *)path);
  if (refusal) REQUIRE(strstr(cli, refusal) && strstr(cli, "\"entries\":[]"));
  char *body = program(path, NULL);
  request(CHECK, body, proof[CHECK], refusal ? 422 : 200, cli);
  free(body);
}

static void bounds(const char *path, const char *name, unsigned p, unsigned w) {
  char expected[128];
  RUN(0, "bounds", (char *)path, (char *)name);
  snprintf(expected, sizeof expected, "P=%u W=%ums\n", p, w);
  REQUIRE(!strcmp(cli, expected));
  snprintf(expected, sizeof expected, "{\"prompts\":%u,\"wall_ms\":%u}\n", p, w);
  char *body = program(path, name);
  request(BOUNDS, body, proof[BOUNDS], 200, expected);
  free(body);
}

static void find(const char *sig, int matches) {
  char query[160], expected[4096];
  RUN(0, "--db", "graph.db", "find", (char *)sig);
  int rows = 0;
  for (char *p = cli; *p; ++p) {
    if (*p == '\n') {
      ++rows;
      *p = p[1] ? ',' : '\0';
      if (!*p) break;
    }
  }
  REQUIRE(rows == matches && strlen(cli) < 4000);
  snprintf(expected, sizeof expected, "{\"matches\":[%s]}\n", cli);
  snprintf(query, sizeof query, "{\"signature\":\"%s\"}", sig);
  request(FIND, query, proof[FIND], 200, expected);
}

static void graph(void) {
  /* Compare the entire private SQLite file before and after refused work. */
  RUN(0, "--db", "graph.db", "add", "../../test/s3/graph.lang");
  FILE *db = fopen("graph.db", "rb");
  REQUIRE(db && !fseek(db, 0, SEEK_END));
  long n = ftell(db);
  REQUIRE(n > 0 && n < (long)sizeof cli && !fseek(db, 0, SEEK_SET));
  char *prior = malloc((size_t)n);
  REQUIRE(prior && fread(prior, 1, n, db) == (size_t)n && !fclose(db));

  start(1, "graph.db");
  find("Nat", 4);
  find("Flag", 0);
  request(FIND, "{\"signature\":\"UnknownType\"}", proof[FIND], 422, ERROR("NAME_UNKNOWN"));
  request(FIND, "{\"signature\":\"Nat := 1 def added : Nat\"}",
          proof[FIND], 422, ERROR("DB_SIGNATURE"));
  request(CHECK, "{\"source\":\"def copy := seed\"}", proof[CHECK], 422, NULL);
  REQUIRE(strstr(response, "\"code\":\"NAME_UNKNOWN\""));
  request(CHECK, "{\"source\":\"def seed := 999\"}", proof[CHECK], 200, vector[CHECK].result);
  request(CHECK, "{\"source\":\"def x := seed\"}", proof[CHECK], 422, NULL);
  REQUIRE(strstr(response, "\"code\":\"NAME_UNKNOWN\""));
  find("Nat", 4);

  sqlite3 *writer = NULL;
  REQUIRE(sqlite3_open("graph.db", &writer) == SQLITE_OK);
  REQUIRE(sqlite3_exec(writer, "BEGIN IMMEDIATE", NULL, NULL, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_exec(writer, "DELETE FROM state", NULL, NULL, NULL) == SQLITE_OK);
  request(FIND, vector[FIND].request, proof[FIND], 200, NULL);
  REQUIRE(strstr(response, SEED_KEY));
  REQUIRE(sqlite3_exec(writer, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_exec(writer, "BEGIN EXCLUSIVE", NULL, NULL, NULL) == SQLITE_OK);
  request(FIND, vector[FIND].request, proof[FIND], 422, ERROR("DB_BUSY"));
  REQUIRE(sqlite3_exec(writer, "ROLLBACK", NULL, NULL, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_close(writer) == SQLITE_OK);
  RUN(1, "--db", "graph.db", "add", "../../test/s3/shift.lang");
  char *failure = load("cli.err");
  REQUIRE(!*cli && strstr(failure, "DB_REPAIR"));
  free(failure);
  find("Nat", 4);
  db = fopen("graph.db", "rb");
  REQUIRE(db && fread(cli, 1, sizeof cli, db) == (size_t)n && !fclose(db));
  REQUIRE(!memcmp(prior, cli, (size_t)n));
  free(prior);
  RUN(0, "--db", "graph.db", "add", "../../test/s3/change.lang");
  find("Nat", 4);
  REQUIRE(!strstr(response, SEED_KEY));
  finish(0);

  start(1, "no.db");
  request(FIND, vector[FIND].request, NULL, 402, "PAYMENT_REQUIRED");
  request(FIND, vector[FIND].request, proof[FIND], 422, ERROR("DB_OPEN"));
  request(CHECK, vector[CHECK].request, proof[CHECK], 200, vector[CHECK].result);
  finish(0);
  REQUIRE(access("no.db", F_OK) && errno == ENOENT);
}

static void inputs(void) {
  start(1, NULL);
  request(FIND, vector[FIND].request, proof[FIND], 422, ERROR("DB_REQUIRED"));
  for (size_t i = 0; i < COUNT(bad_inputs); ++i) {
    int r = bad_inputs[i].route;
    request(r, bad_inputs[i].body, proof[r], 400, ERROR("BAD_REQUEST"));
  }
  request(CHECK, "{}", NULL, 400, ERROR("BAD_REQUEST"));
  request(CHECK, "{ \"\\u0073ource\" : \"def a := \\\"\\ud83d\\udeb2\\\"\" }",
          proof[CHECK], 200, vector[CHECK].result);
  request(BOUNDS, "{\"name\":\"absent\",\"source\":\"def a := 1\"}",
          proof[BOUNDS], 422, ERROR("TASK_BOUND"));
  request(BOUNDS, "{\"name\":\"a\",\"source\":\"def a := 1\"}",
          proof[BOUNDS], 422, ERROR("TASK_BOUND"));
  request(BOUNDS, "{\"name\":\"a\",\"source\":\"def a := done 1 def b := nope\"}",
          proof[BOUNDS], 422, ERROR("NAME_UNKNOWN"));
  request(BOUNDS, "{\"name\":\"ready\",\"source\":\"def ready := done 1\"}",
          proof[BOUNDS], 200, vector[BOUNDS].result);
  request(CHECK, vector[CHECK].request, "", 402, "INVALID_FIXTURE");
  char changed[1200];
  snprintf(changed, sizeof changed, "%s=", proof[CHECK]);
  request(CHECK, vector[CHECK].request, changed, 402, "INVALID_FIXTURE");
  strcpy(changed, proof[CHECK]);
  changed[strlen(changed) / 2] ^= 1;
  request(CHECK, vector[CHECK].request, changed, 402, "INVALID_FIXTURE");
  check_program("../../test/s11/admission.lang", NULL);
  check_program("../../test/s2/original.lang", "TYPE_ARITY");
  check_program("../../test/ir/tree.lang", "REFUSE_RUNTIME_TREE");
  check_program("../../test/ir/closure.lang", "REFUSE_RUNTIME_CLOSURE");
  check_program("../../test/s9/bad-law.lang", "PATH_END");
  check_program("../../test/s10/dynamic.lang", "WASM_RESERVE");
  check_program("../../examples/ports/audit.lang", NULL);
  check_program("../../test/s9/progress.lang", NULL);
  bounds("../../examples/ports/audit.lang", "audit", 7, 20111);
  bounds("../../examples/ports/sections.lang", "frontEight", 48, 20626);
  bounds("../../examples/ports/sections.lang", "backEight", 48, 20626);
  bounds("../../examples/ports/sections.lang", "sections", 12, 20167);
  char *sections = load("../../examples/ports/sections.lang");
  char *part = load("../../test/s10/unsplit.part");
  REQUIRE(strlen(sections) + strlen(part) < sizeof cli);
  strcpy(cli, sections);
  strcat(cli, part);
  free(sections);
  free(part);
  file("unsplit.lang", cli);
  check_program("unsplit.lang", "TASK_BOUND");
  REQUIRE(strstr(response, "\"def\":\"allSections\""));
  request(CHECK, vector[CHECK].request, proof[CHECK], 200, vector[CHECK].result);
  finish(0);
}

static void raw(const char *head, const char *body, int code, const char *expected) {
  REQUIRE(fputs(head, input) >= 0);
  send_bytes(body, strlen(body));
  receive(code, code == 200 ? CHECK : -1, NULL, 0, expected);
}

static void terminal(const char *s, int code, const char *expected) {
  start(1, NULL);
  send_bytes(s, strlen(s));
  REQUIRE(!fclose(input));
  input = NULL;
  receive(code, -1, NULL, 1, expected);
  finish(0);
}

static void framing(void) {
  start(1, NULL);
  /* Give the process three complete frames before reading any reply. */
  const char *sample = vector[CHECK].request;
  REQUIRE(fprintf(input, POST HOST MEDIA "Content-Length: 2\r\n\r\n{}"
                  POST HOST MEDIA "PAYMENT-SIGNATURE: %s\r\nContent-Length: %zu\r\n\r\n%s"
                  POST HOST MEDIA "Content-Length: %zu\r\n\r\n%s",
                  proof[CHECK], strlen(sample), sample, strlen(sample), sample) > 0);
  REQUIRE(!fflush(input));
  receive(400, -1, NULL, 0, ERROR("BAD_REQUEST"));
  receive(200, CHECK, NULL, 0, vector[CHECK].result);
  receive(402, CHECK, "PAYMENT_REQUIRED", 0, NULL);
  raw("POST /v1/add HTTP/1.1\r\n" HOST MEDIA "Content-Length: 2\r\n\r\n",
      "{}", 404, ERROR("NOT_FOUND"));
  raw("POST /v1/find?db=test HTTP/1.1\r\n" HOST MEDIA "Content-Length: 2\r\n\r\n",
      "{}", 404, ERROR("NOT_FOUND"));
  raw("GET /v1/check HTTP/1.1\r\n" HOST "Content-Length: 0\r\n\r\n",
      "", 405, ERROR("METHOD"));
  raw(POST HOST "Content-Length: 2\r\nContent-Type: text/plain\r\n\r\n",
      "{}", 415, ERROR("MEDIA_TYPE"));
  raw(POST HOST "Content-Length: 2\r\n\r\n", "{}", 415, ERROR("MEDIA_TYPE"));
  raw(POST HOST MEDIA "Content-Length: 0\r\n\r\n", "", 400, ERROR("BAD_REQUEST"));
  char nul[] = "{\"source\":\"def a := 1\"}\0{}";
  REQUIRE(fprintf(input, POST HOST MEDIA "Content-Length: %zu\r\n\r\n", sizeof nul - 1) > 0);
  send_bytes(nul, sizeof nul - 1);
  receive(400, -1, NULL, 0, ERROR("BAD_REQUEST"));

  const char *s = vector[CHECK].request;
  char buf[HEAD_CAP + 64];
  int n = snprintf(buf, sizeof buf, POST "hOsT:\tparley.invalid  \r\n"
                   "content-type: application/json\r\npayment-SIGNATURE: %s\r\n"
                   "content-length: %zu\r\nX-Pad: ", proof[CHECK], strlen(s));
  REQUIRE(n > 0 && n < (int)HEAD_CAP - 4);
  memset(buf + n, 'x', HEAD_CAP - 4 - (size_t)n);
  strcpy(buf + HEAD_CAP - 4, "\r\n\r\n");
  raw(buf, s, 200, vector[CHECK].result);
  strcpy(buf + HEAD_CAP - 4, "x\r\n\r\n");
  REQUIRE(fprintf(input, POST HOST MEDIA "Content-Length: %zu\r\nConnection: close\r\n\r\n%s",
                  strlen(s), s) > 0 && !fflush(input));
  receive(402, CHECK, "PAYMENT_REQUIRED", 1, NULL);
  finish(0);

  terminal(buf, 431, ERROR("HEADER_LIMIT"));
  for (size_t i = 0; i < COUNT(bad_headers); ++i) {
    snprintf(buf, sizeof buf, POST HOST MEDIA "Content-Length: 2\r\n%s\r\n{}", bad_headers[i]);
    terminal(buf, 400, ERROR("BAD_REQUEST"));
  }
  terminal(POST MEDIA "Content-Length: 2\r\n\r\n{}", 400, ERROR("BAD_REQUEST"));
  terminal(POST "Host: localhost\r\n" MEDIA "Content-Length: 2\r\n\r\n{}", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Length: 1048577\r\n\r\nabc", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "\r\n", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Length: +2\r\n\r\n{}", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Length: 2x\r\n\r\n{}", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Length: 2\r\n\r\n{", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Len", 400, ERROR("BAD_REQUEST"));
  terminal("POST /v1/check HTTP/1.1\n\n", 400, ERROR("BAD_REQUEST"));
  terminal(POST HOST MEDIA "Content-Length: 2097153\r\n\r\n", 413, ERROR("BODY_LIMIT"));
  terminal(POST HOST MEDIA "Content-Length: 18446744073709551616\r\n\r\n", 413, ERROR("BODY_LIMIT"));
  start(1, NULL);
  REQUIRE(!fclose(output));
  output = NULL;
  REQUIRE(fputs(POST HOST MEDIA "Content-Length: 2\r\n\r\n{}", input) >= 0 && !fflush(input));
  finish(2);
}

/* Use the ordinary diagnostic writer as the oracle for exact byte counts.
   A long declaration name varies only the def field at these lengths. */
static void result_edges(void) {
  char *text = malloc(2 * RESULT_CAP + 64);
  REQUIRE(text);
  size_t name = RESULT_CAP - 1024;
  for (size_t i = 0; i < 5; ++i) {
    memcpy(text, "def ", 4);
    memset(text + 4, 'a', name);
    strcpy(text + 4 + name, " := absent\n");
    file("edge.lang", text);
    RUN(1, "check", "--json", "edge.lang");
    REQUIRE(strstr(cli, "\"code\":\"NAME_UNKNOWN\""));
    size_t bytes = strlen(cli);
    if (!i) {
      REQUIRE(bytes > name && bytes < RESULT_CAP);
      name += RESULT_CAP - bytes - 1;
      continue;
    }
    if (i < 4) REQUIRE(bytes == RESULT_CAP + i - 2);
    else REQUIRE(bytes > 2 * RESULT_CAP);
    char *body = program("edge.lang", NULL);
    if (bytes <= RESULT_CAP) request(CHECK, body, proof[CHECK], 422, cli);
    else request(CHECK, body, proof[CHECK], 500, ERROR("RESULT_LIMIT"));
    free(body);
    name = i < 3 ? name + 1 : 2 * RESULT_CAP;
  }
  free(text);
  REQUIRE(!unlink("edge.lang"));
  request(CHECK, vector[CHECK].request, proof[CHECK], 200, vector[CHECK].result);
}

static void limits(void) {
  start(1, "graph.db");
  result_edges();
  char *body = malloc(2 * BODY_CAP + 1);
  REQUIRE(body);
  size_t n = strlen(vector[CHECK].request);
  memcpy(body, vector[CHECK].request, n);
  memset(body + n, ' ', 2 * BODY_CAP - n);
  body[BODY_CAP] = 0;
  request(CHECK, body, proof[CHECK], 200, vector[CHECK].result);
  body[BODY_CAP] = ' ';
  body[BODY_CAP + 1] = 0;
  request(CHECK, body, proof[CHECK], 413, ERROR("BODY_LIMIT"));
  body[BODY_CAP + 1] = ' ';
  body[2 * BODY_CAP] = 0;
  request(CHECK, body, NULL, 413, ERROR("BODY_LIMIT"));
  memset(body, '[', 513);
  memset(body + 513, ']', 513);
  body[1026] = 0;
  request(CHECK, body, NULL, 400, ERROR("BAD_REQUEST"));
  free(body);
  request(CHECK, vector[CHECK].request, proof[CHECK], 200, vector[CHECK].result);
  FILE *many = fopen("many.lang", "wb");
  REQUIRE(many);
  for (int i = 0; i < 600; ++i) REQUIRE(fprintf(many, "def item%d := 0\n", i) > 0);
  REQUIRE(!fclose(many));
  RUN(0, "--db", "graph.db", "add", "many.lang");
  RUN(0, "--db", "graph.db", "find", "Nat");
  REQUIRE(strlen(cli) > RESULT_CAP);
  request(FIND, vector[FIND].request, proof[FIND], 500, ERROR("RESULT_LIMIT"));
  find("Flag", 0);
  finish(0);
}

/* Validate the drafts against the independent wire vectors and the running
   MCP binary. SQLite is already part of the offline build. */
static sqlite3 *json;

static void expect(const char *doc, const char *sql, const char *arg) {
  sqlite3_stmt *s = NULL;
  REQUIRE(sqlite3_prepare_v2(json, sql, -1, &s, NULL) == SQLITE_OK);
  REQUIRE(sqlite3_bind_text(s, 1, doc, -1, SQLITE_STATIC) == SQLITE_OK);
  if (arg) REQUIRE(sqlite3_bind_text(s, 2, arg, -1, SQLITE_STATIC) == SQLITE_OK);
  int ok = sqlite3_step(s) == SQLITE_ROW && sqlite3_column_int(s, 0) == 1;
  if (!ok) fprintf(stderr, "Failed draft check: %s\n", sql);
  REQUIRE(ok);
  REQUIRE(sqlite3_finalize(s) == SQLITE_OK);
}

static char *document(const char *path) {
  char *s = load(path);
  REQUIRE(utf8_valid(s, strlen(s)));
  expect(s, "SELECT json_valid(?1)", NULL);
  expect(s, "SELECT NOT EXISTS(SELECT 1 FROM json_tree(?1) "
            "GROUP BY parent,key HAVING count(*)>1)", NULL);
  return s;
}

static void registry(void) {
  char *reg = document("../../server.json");
  expect(reg, "SELECT ?1->>'name'='io.github.MavenRain/parley-lang' "
              "AND length(?1->>'description') BETWEEN 1 AND 100 "
              "AND ?1->'remotes' IS NULL AND ?1->'packages' IS NULL "
              "AND ?1->>'$.$schema'='https://static.modelcontextprotocol.io/schemas/2025-12-11/server.schema.json'",
         NULL);
  file("cli.in", "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\","
       "\"params\":{\"protocolVersion\":\"2025-11-25\",\"capabilities\":{},"
       "\"clientInfo\":{\"name\":\"test\",\"version\":\"1\"}}}\n"
       "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
       "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n");
  RUN(0, "--db", "private.db", "mcp");
  char *tools = strchr(cli, '\n');
  REQUIRE(tools);
  *tools++ = 0;
  expect(reg, "SELECT ?1->>'version'=?2->>'$.result.serverInfo.version' AND "
              "?2->>'$.result.serverInfo.name'='langc'", cli);
#define META "$._meta.\"io.modelcontextprotocol.registry/publisher-provided\""
  expect(reg,
    "WITH meta(m) AS (SELECT ?1->'" META "') "
    "SELECT m->'draft'='true' AND m->'listingApproved'='false' AND m->>'transport'='stdio' "
    "AND m->>'command'='build/langc' AND m->'args'='[\"--db\",\"build/private.db\",\"mcp\"]' "
    "AND m->'protocolVersions'='[\"2025-11-25\",\"2025-06-18\"]' "
    "AND m->'limits'='{\"lineBytes\":4194304,\"argumentBytes\":1048576,\"replyBytes\":8388608}' "
    "AND (SELECT count(*) FROM json_each(m,'$.tools'))=9 "
    "AND json_array_length(?2,'$.result.tools')=9 "
    "AND NOT EXISTS(SELECT 1 FROM json_each(?2,'$.result.tools') t "
    "LEFT JOIN json_each(m,'$.tools') d ON d.key=t.value->>'name' "
    "WHERE d.value IS NULL OR d.value->'required' IS NOT t.value->'$.inputSchema.required' "
    "OR d.value->'inputs' IS NOT (SELECT json_group_array(key) FROM "
    "json_each(t.value,'$.inputSchema.properties') WHERE value->>'type'='string') "
    "OR t.value->'$.inputSchema.additionalProperties' IS NOT 'false') FROM meta", tools);
#undef META
  file("cli.in", "");
  free(reg);
}

static void responses(const char *api) {
  static const struct { int status; const char *component, *body; } errors[] = {
    {400, "BadRequest", ERROR("BAD_REQUEST")}, {404, "NotFound", ERROR("NOT_FOUND")},
    {405, "Method", ERROR("METHOD")}, {413, "BodyLimit", ERROR("BODY_LIMIT")},
    {415, "MediaType", ERROR("MEDIA_TYPE")}, {431, "HeaderLimit", ERROR("HEADER_LIMIT")},
    {500, "Internal", ERROR("RESULT_LIMIT")}
  };
  char sql[1024];
  for (size_t i = 0; i < COUNT(errors); ++i) {
    snprintf(sql, sizeof sql,
      "SELECT (SELECT count(*) FROM json_each(?1,'$.paths') "
      "WHERE value->>'$.post.responses.%d.$ref'='#/components/responses/%s')=3 "
      "AND ?1->'$.components.responses.%s.content.\"application/json\".example'=json(?2)",
      errors[i].status, errors[i].component, errors[i].component);
    expect(api, sql, errors[i].body);
  }
  expect(api,
    "SELECT NOT EXISTS(SELECT 1 FROM json_each(?1,'$.paths') p "
    "WHERE (SELECT count(*) FROM json_each(p.value))!=1 "
    "OR (SELECT count(*) FROM json_each(p.value,'$.post.responses'))!=10) "
    "AND NOT EXISTS(SELECT 1 FROM json_each(?1,'$.components.responses') "
    "WHERE value->>'$.content.\"application/json\".schema.$ref' IS NOT '#/components/schemas/Error')",
    NULL);
  expect(api,
    "WITH doc(d) AS (SELECT ?1->'$.components.schemas') "
    "SELECT d->'$.CheckResult.properties.ok.const'='true' "
    "AND d->'$.CheckFailure.properties.ok.const'='false' "
    "AND d->>'$.CheckFailure.properties.diagnostics.minItems'=1 "
    "AND d->>'$.CheckFailure.properties.entries.maxItems'=0 "
    "AND d->>'$.BoundsResult.properties.prompts.maximum'=64 "
    "AND d->>'$.Entry.properties.prompts.maximum'=64 "
    "AND d->>'$.FindInput.properties.signature.minLength'=1 "
    "AND d->>'$.BoundsInput.properties.name.minLength'=1 "
    "AND d->'$.Quote.properties.error.enum'="
    "'[\"PAYMENT_REQUIRED\",\"FIXTURE_DISABLED\",\"INVALID_FIXTURE\"]' FROM doc", NULL);
}

static void discovery(void) {
  REQUIRE(sqlite3_open(":memory:", &json) == SQLITE_OK);
  registry();
  char *fund = document("../../funding.json");
  char *donate = document("../../.well-known/ai-donate.json");
  expect(fund, "SELECT ?1->>'status'='draft' AND ?1->'paymentsEnabled'='false' "
         "AND ?1->>'prices'='PLACEHOLDER_PRICES' AND ?1->>'payee'='PLACEHOLDER_PAYEE' "
         "AND ?1->>'facilitator'='PLACEHOLDER_FACILITATOR' "
         "AND ?1->>'$.agentFund.milestone'='PLACEHOLDER_MILESTONE' "
         "AND ?1->'$.agentFund.launched'='false' "
         "AND ?1->'channels'='{\"github\":\"PLACEHOLDER_GITHUB\","
         "\"open_collective\":\"PLACEHOLDER_OPEN_COLLECTIVE\",\"patreon\":\"PLACEHOLDER_PATREON\"}' "
         "AND ?2->>'manifest'='../funding.json' AND ?2->>'status'='draft' "
         "AND ?2->'paymentsEnabled'='false' AND ?2->>'payee'=?1->>'payee' "
         "AND ?2->>'facilitator'=?1->>'facilitator' AND ?2->>'prices'=?1->>'prices'", donate);
  free(donate);
  free(fund);
  char *llms = load("../../llms.txt");
  REQUIRE(!strncmp(llms, "# parley-lang\n", 14) && utf8_valid(llms, strlen(llms)));
  REQUIRE(strstr(llms, "offline") && strstr(llms, "placeholder") && strstr(llms, "draft"));
  const char *links[] = {"server.json", "openapi.json", "funding.json", ".well-known/ai-donate.json",
                         "SKILL.md", "docs/SERVICE.md", "docs/MCP.md"};
  for (size_t i = 0; i < COUNT(links); ++i) {
    char path[128], link[128];
    snprintf(path, sizeof path, "../../%s", links[i]);
    snprintf(link, sizeof link, "](%s)", links[i]);
    REQUIRE(strstr(llms, link) && !access(path, R_OK));
  }
  free(llms);

  char *api = document("../../openapi.json");
  responses(api);
  expect(api, "SELECT ?1->>'openapi'='3.1.0' AND ?1->>'$.servers[0].url'='" ORIGIN "' "
         "AND json_array_length(?1,'$.servers')=1 AND ?1->>'x-transport'='stdio-http/1.1' "
         "AND (SELECT count(*) FROM json_each(?1,'$.paths'))=3 "
         "AND ?1->'x-limits'='{\"headerBytes\":8192,\"bodyBytes\":1048576,"
         "\"drainBytes\":2097152,\"responseBytes\":65536}' "
         "AND ?1->>'$.components.parameters.Proof.name'='PAYMENT-SIGNATURE' "
         "AND ?1->>'$.components.parameters.Proof.in'='header' "
         "AND ?1->'$.components.parameters.Proof.required'='false'", NULL);
  expect(api, "SELECT NOT EXISTS(SELECT 1 FROM json_tree(?1) WHERE key='$ref' AND "
         "(value NOT GLOB '#/components/*/*' OR json_type(?1,'$'||replace(substr(value,2),'/','.') "
         ") IS NULL))", NULL);
  const char *schemas[] = {"Check", "Find", "Bounds"};
  const char *keys[] = {"[\"source\"]", "[\"signature\"]", "[\"source\",\"name\"]"};
  for (int i = 0; i < ROUTES; ++i) {
    char sql[2048];
    snprintf(sql, sizeof sql,
      "WITH op(x) AS (SELECT ?1->'$.paths.\"/v1/%s\".post'),"
      "inp(y) AS (SELECT ?1->'$.components.schemas.%sInput') "
      "SELECT x->>'operationId'='%s' AND x->>'$.parameters[0].$ref'='#/components/parameters/Proof' "
      "AND x->'$.requestBody.required'='true' AND x->>'$.requestBody.content.\"application/json\".schema.$ref'"
      "='#/components/schemas/%sInput' AND y->'additionalProperties'='false' AND y->'required'=?2 "
      "AND (SELECT json_group_array(key) FROM json_each(y,'$.properties') "
      "WHERE value->>'type'='string')=?2 "
      "AND (SELECT count(*) FROM json_each(y,'$.properties'))=json_array_length(?2) "
      "AND x->'$.responses.200.headers.PAYMENT-RESPONSE' IS NOT NULL "
      "AND x->'$.responses.402.headers.PAYMENT-REQUIRED' IS NOT NULL "
      "AND (SELECT count(*) FROM json_each(x,'$.responses') WHERE "
      "key IN ('200','400','402','404','405','413','415','422','431','500'))=10 FROM op,inp",
      vector[i].name, schemas[i], vector[i].name, schemas[i]);
    expect(api, sql, keys[i]);
    const char *rejected = i == CHECK
      ? "r->>'$.422.content.\"application/json\".schema.$ref'='#/components/schemas/CheckFailure'"
      : "r->>'$.422.$ref'='#/components/responses/Rejected'";
    snprintf(sql, sizeof sql,
      "WITH op(r) AS (SELECT ?1->'$.paths.\"/v1/%s\".post.responses') "
      "SELECT r->>'$.200.content.\"application/json\".schema.$ref'='#/components/schemas/%sResult' "
      "AND r->>'$.402.content.\"application/json\".schema.$ref'='#/components/schemas/Quote' "
      "AND r->>'$.402.headers.PAYMENT-REQUIRED.$ref'='#/components/headers/Required' "
      "AND r->>'$.200.headers.PAYMENT-RESPONSE.$ref'='#/components/headers/Receipt' "
      "AND %s FROM op", vector[i].name, schemas[i], rejected);
    expect(api, sql, NULL);
    const char *where[] = {"requestBody", "responses.200", "responses.402"};
    const char *data[] = {vector[i].request, vector[i].result, required[i]};
    for (size_t j = 0; j < COUNT(where); ++j) {
      snprintf(sql, sizeof sql, "SELECT ?1->'$.paths.\"/v1/%s\".post.%s.content."
               "\"application/json\".example'=json(?2)", vector[i].name, where[j]);
      expect(api, sql, data[j]);
    }
  }
  free(api);
  REQUIRE(sqlite3_close(json) == SQLITE_OK);
}

static int example(const char *name, const char *kind) {
  for (int i = 0; i < ROUTES; ++i) {
    if (strcmp(name, vector[i].name)) continue;
    const char *s = vector[i].request;
    if (strcmp(kind, "offer") && strcmp(kind, "proof") && strcmp(kind, "invalid")) return 2;
    printf("POST /v1/%s HTTP/1.1\r\n" HOST MEDIA "Content-Length: %zu\r\n", name, strlen(s));
    if (strcmp(kind, "offer"))
      printf("PAYMENT-SIGNATURE: %s\r\n", !strcmp(kind, "proof") ? proof[i] : "invalid");
    printf("\r\n%s", s);
    return fflush(stdout) || ferror(stdout) ? 2 : 0;
  }
  return 2;
}

int main(int argc, char **argv) {
  examples();
  if (argc == 3) return example(argv[1], argv[2]);
  if (argc > 2 || (argc == 2 && strcmp(argv[1], "discovery"))) return 2;
  alarm(60);
  REQUIRE(signal(SIGPIPE, SIG_IGN) != SIG_ERR);
  REQUIRE(mkdtemp(dir) && !chdir(dir));
  file("cli.in", "");
  if (argc == 1) {
    file("seed.lang", "def seed := 1\n");
    RUN(0, "--db", "graph.db", "add", "seed.lang");
    matrix(0);
    matrix(1);
    RUN(2, "serve", "--live");
    REQUIRE(!*cli);
    RUN(2, "serve", "--fixture", "extra");
    REQUIRE(!*cli);
    RUN(0, "fmt", "--check", "../../test/s11/admission.lang");
    RUN(0, "check", "--json", "../../test/s11/admission.lang");
    REQUIRE(strstr(cli, "\"laws_discharged\":3"));
    graph();
    inputs();
    framing();
    limits();
    REQUIRE(!unlink("seed.lang") && !unlink("graph.db") && !unlink("server.err"));
    REQUIRE(!unlink("unsplit.lang") && !unlink("many.lang"));
  }
  discovery();
  REQUIRE(!unlink("cli.in") && !unlink("cli.out") && !unlink("cli.err"));
  REQUIRE(!chdir("../..") && !rmdir(dir));
  printf("S11 service: %u replies, %u quotes, %u successes, %u other refusals, "
         "%u CLI calls, 5 drafts, %u assertions, zero payments or live prompts\n",
         replies, quotes, successes, refusals, commands, checks);
  return 0;
}
