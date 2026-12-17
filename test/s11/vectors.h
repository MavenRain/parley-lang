/* Independent S11 wire examples. No keys, provider or paid endpoint. */
#ifndef PARLEY_SERVICE_VECTORS_H
#define PARLEY_SERVICE_VECTORS_H

#define BODY_CAP 1048576u
#define HEAD_CAP 8192u
#define RESULT_CAP 65536u
#define ORIGIN "http://parley.invalid"
#define ERROR(code) "{\"error\":\"" code "\"}\n"
#define SEED_KEY "6002a9d48339e8e2792bb65666a38317af175ea4baf3a1f1" \
                 "781d377ecdd5458918fe4f33b9ccf5ccce7ef99f0775c79a"

enum { CHECK, FIND, BOUNDS, ROUTES };

static const struct {
  const char *name, *cents, *request, *result;
} vector[] = {
  {"check", "2", "{\"source\":\"def amount := 42\"}",
   "{\"schema\":\"parley-check-v1\",\"ok\":true,\"counts\":{\"parsed\":1,"
   "\"typed\":1,\"laws_discharged\":0},\"entries\":[],\"diagnostics\":[]}\n"},
  {"find", "1", "{\"signature\":\"Nat\"}",
   "{\"matches\":[{\"name\":\"seed\",\"key\":\"" SEED_KEY "\"}]}\n"},
  {"bounds", "3", "{\"source\":\"def ready := done 1\",\"name\":\"ready\"}",
   "{\"prompts\":0,\"wall_ms\":20002}\n"}
};

/* Each row must fail as a bad request even with the correct proof. */
static const struct {
  int route;
  const char *body;
} bad_inputs[] = {
  {CHECK, ""}, {CHECK, "{"}, {CHECK, "[]"}, {CHECK, "null"},
  {CHECK, "{\"source\":false}"}, {CHECK, "{\"source\":42}"},
  {CHECK, "{\"source\":0.125}"}, {CHECK, "{\"source\":[\"s\"]}"},
  {CHECK, "{\"source\":{\"source\":\"s\"}}"},
  {CHECK, "{\"source\":\"a\",\"\\u0073ource\":\"b\"}"},
  {CHECK, "{\"source\":\"def a := 1\"}x"},
  {CHECK, "{\"source\":\"\\ud800\"}"}, {CHECK, "{\"source\":\"\xc0\x80\"}"},
  {CHECK, "{\"source\":\"def good := 1\\u0000def bad\"}"},
  {CHECK, "{\"source\":\"def x := 1\",\"file\":\"input\"}"},
  {CHECK, "{\"source\":\"def x := 1\",\"name\":\"x\"}"},
  {CHECK, "{\"source\\u0000\":\"def x := 1\"}"},
  {BOUNDS, "{\"source\":\"def x := 1\"}"}, {BOUNDS, "{\"name\":\"x\"}"},
  {BOUNDS, "{\"source\":\"\",\"name\":\"\"}"},
  {BOUNDS, "{\"source\":\"\",\"name\":\"x\\u0000\"}"},
  {FIND, "{\"signature\":\"\"}"}, {FIND, "{\"signature\":\"Nat\\u0000\"}"},
  {FIND, "{\"signature\":\"Nat\",\"db\":\"other.db\"}"},
  {FIND, "{\"signature\":\"Nat\",\"source\":\"def extra := 0\"}"},
  {FIND, "{\"signature\":\"Nat\",\"amount\":\"1\"}"}
};

static const char *const bad_headers[] = {
  "Host: parley.invalid\r\n", "Content-Length: 2\r\n", "Content-Length: 0\r\n",
  "Transfer-Encoding: chunked\r\n", "content-type: application/json\r\n",
  "Expect: 100-continue\r\n", "Upgrade: h2c\r\n",
  "Content-Encoding: gzip\r\n", "Connection: other\r\n",
  "Connection: close\r\nConnection: close\r\n",
  "PAYMENT-SIGNATURE: x\r\npayment-signature: y\r\n",
  " Header: bad\r\n", "Bad : value\r\n", "Bad\r\n", "X: a\001b\r\n"
};
#endif
