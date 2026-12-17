/* Exercise the standalone counter through its public streams. */
#define _DARWIN_C_SOURCE 1
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define REQUIRE(x) check(!!(x), #x, __LINE__)
#define SPAN "2026-12-15T00:00Z 2026-12-17T00:00Z\n"
#define HEADER "parley-measure-v1 fixture " SPAN
#define FULL "traffic complete\npayments complete\nadoption complete\n"
#define START HEADER FULL
#define AT "2026-12-15T00:00Z "
#define DATA AT "sample "
#define AGENT DATA "traffic 1 1 agent\n"
#define PAID DATA "payments 1 settled\n"
#define USE DATA "adoption 1 1 used\n"
#define EMPTY "end 0\n"
#define ONE "end 1\n"
#define TWO "end 2\n"

static unsigned checks, runs, refused;
static char out[8192], err[512];

static void check(int ok, const char *what, int line) {
  ++checks;
  if (!ok) {
    fprintf(stderr, "measuretool line %d, run %u: %s\n%s", line, runs, what, err);
    exit(1);
  }
}

static void collect(FILE *file, char *text, size_t cap) {
  REQUIRE(!fseek(file, 0, SEEK_SET));
  size_t n = fread(text, 1, cap, file);
  int complete_text = n < cap && !ferror(file) && !memchr(text, 0, n);
  /* A failed check can print err. Never show an invalid capture. */
  text[complete_text ? n : 0] = 0;
  REQUIRE(complete_text);
  REQUIRE(!fclose(file));
}

enum Stream { NORMAL, EXTRA_ARG, NO_INPUT, NO_OUTPUT, CHECK_LAWS };

static void invoke(const char *data, size_t len, int status, const char *error, enum Stream mode) {
  FILE *in = tmpfile(), *report = tmpfile(), *diag = tmpfile();
  if (mode != CHECK_LAWS) ++runs;
  REQUIRE(in && report && diag);
  REQUIRE(fwrite(data, 1, len, in) == len && !fseek(in, 0, SEEK_SET));
  pid_t pid = fork();
  REQUIRE(pid >= 0);
  if (!pid) {
    if (dup2(fileno(in), 0) < 0 || dup2(fileno(report), 1) < 0 ||
        dup2(fileno(diag), 2) < 0) _exit(126);
    alarm(10);
    if (mode == NO_INPUT) close(0);
    if (mode == NO_OUTPUT) close(1);
    if (mode == CHECK_LAWS)
      execl("build/langc", "langc", "check", "--json", "test/s12/counts.lang", (char *)NULL);
    else
      execl("build/measure", "measure", mode == EXTRA_ARG ? "extra" : NULL, (char *)NULL);
    _exit(127);
  }
  int code;
  pid_t done;
  do { done = waitpid(pid, &code, 0); } while (done < 0 && errno == EINTR);
  REQUIRE(done == pid && WIFEXITED(code));
  REQUIRE(!fclose(in));
  collect(report, out, sizeof out);
  collect(diag, err, sizeof err);
  REQUIRE(WEXITSTATUS(code) == status);
  REQUIRE(!strcmp(err, error));
  if (status) {
    ++refused;
    REQUIRE(!out[0]);
  }
}

static void run(const char *data, size_t len, int status, const char *error) {
  invoke(data, len, status, error, NORMAL);
}

static void golden(const char *source, const char *answer) {
  char data[3073], expected[sizeof out];
  FILE *in = fopen(source, "rb"), *want = fopen(answer, "rb");
  REQUIRE(in && want);
  collect(in, data, sizeof data);
  collect(want, expected, sizeof expected);
  for (int i = 0; i < 2; ++i) {
    run(data, strlen(data), 0, "");
    REQUIRE(!strcmp(out, expected));
  }
}

static void refusals(void) {
  static const struct {
    const char *data, *reason;
  } cases[] = {
    {"", "header at line 1"},
    {"parley-measure-v2 fixture " SPAN FULL EMPTY, "header at line 1"},
    {"parley-measure-v1 other " SPAN FULL EMPTY, "header at line 1"},
    {"parley-measure-v1 fixture 2026-12-17T00:00Z 2026-12-17T00:00Z\n" FULL EMPTY,
     "header at line 1"},
    {"parley-measure-v1 fixture 2026-12-18T00:00Z 2026-12-17T00:00Z\n" FULL EMPTY,
     "header at line 1"},
    {HEADER "traffic full\npayments missing\nadoption complete\n" EMPTY, "coverage at line 2"},
    {HEADER "traffic partial\ntraffic complete\nadoption complete\n" EMPTY, "coverage at line 3"},
    {HEADER "traffic complete\npayments complete\n" EMPTY, "coverage at line 4"},
    {START "2026-02-29T00:00Z test payments 1 quote\n" ONE, "row at line 5"},
    {START "2100-02-29T00:00Z sample payments 1 settled\n" ONE, "row at line 5"},
    {START "2026-04-31T00:00Z sample payments 1 settled\n" ONE, "row at line 5"},
    {START "2026-00-01T00:00Z sample payments 1 settled\n" ONE, "row at line 5"},
    {START "2026-12-15T24:00Z sample payments 1 settled\n" ONE, "row at line 5"},
    {START "2026-12-15T10:60Z sample payments 1 settled\n" ONE, "row at line 5"},
    {START "2026-12-15T10:00+01 sample payments 1 settled\n" ONE, "row at line 5"},
    {START AT "unknown payments 1 settled\n" ONE, "row at line 5"},
    {START DATA "other 1 settled\n" ONE, "row at line 5"},
    {START DATA "payments fixture:check settled\n" ONE, "row at line 5"},
    {START DATA "payments 01 settled\n" ONE, "row at line 5"},
    {START DATA "payments 0 settled\n" ONE, "row at line 5"},
    {START DATA "payments 10000 settled\n" ONE, "row at line 5"},
    {START DATA "payments 18446744073709551616 settled\n" ONE, "row at line 5"},
    {START DATA "payments 1 success\n" ONE, "row at line 5"},
    {START DATA "payments 1 settled extra\n" ONE, "row at line 5"},
    {START DATA "traffic 1 agent\n" ONE, "row at line 5"},
    {START DATA "traffic 1 -1 agent\n" ONE, "row at line 5"},
    {START DATA "traffic 1 1 settled\n" ONE, "row at line 5"},
    {START DATA "adoption 1 1 agent\n" ONE, "row at line 5"},
    {START DATA "adoption 1  1 used\n" ONE, "row at line 5"},
    {START AT "test payments 1 settled extra\n" ONE, "row at line 5"},
    {START AT "evidence traffic 1 1 agent\n" ONE, "source at line 5"},
    {"parley-measure-v1 review " SPAN FULL PAID ONE, "source at line 5"},
    {HEADER "traffic missing\npayments complete\nadoption complete\n" AGENT ONE,
     "source at line 5"},
    {HEADER "traffic complete\npayments missing\nadoption complete\n" PAID ONE,
     "source at line 5"},
    {HEADER "traffic complete\npayments complete\nadoption missing\n" USE ONE,
     "source at line 5"},
    {START AGENT DATA "traffic 1 2 agent\n" TWO, "conflict at line 6"},
    {START USE DATA "adoption 1 1 installed\n" TWO, "conflict at line 6"},
    {START PAID DATA "payments 1 failed\n" TWO, "conflict at line 6"},
    {START PAID "2026-12-17T00:00Z sample payments 1 settled\n" TWO, "conflict at line 6"},
    {START AGENT USE PAID DATA "traffic 1 1 human\nend 4\n", "conflict at line 8"},
    {START AGENT, "end at line 6"},
    {START AGENT TWO, "end at line 6"},
    {START "end 00\n", "end at line 5"},
    {START EMPTY PAID, "end at line 5"},
    {START "end 0", "end at line 5"},
    {START EMPTY EMPTY, "end at line 5"},
    {START "end 0\r\n", "encoding"},
    {START AGENT "\xff\n" TWO, "encoding"}
  };
  for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
    char message[96];
    snprintf(message, sizeof message, "measure: %s\n", cases[i].reason);
    run(cases[i].data, strlen(cases[i].data), 1, message);
  }
  const char binary[] = START EMPTY "\0\n";
  run(binary, sizeof binary - 1, 1, "measure: encoding\n");
}

/* 64 full credits, exactly 3072 input bytes. The next two valid
   schedules cross the byte and row limits independently. */
static void limits(unsigned rows, unsigned wide, size_t size, const char *error) {
  char data[3200] = START;
  size_t n = strlen(data);
  for (unsigned i = 0; i < rows; ++i) {
    unsigned key = i < wide ? i + 100 : i + 10;
    if (rows > 64) key = 1;
    int m = snprintf(data + n, sizeof data - n, DATA "traffic %u %u agent\n", i + 100, key);
    REQUIRE(m > 0 && (size_t)m < sizeof data - n);
    n += (size_t)m;
  }
  int m = snprintf(data + n, sizeof data - n, "end %u\n", rows);
  REQUIRE(m > 0 && (size_t)m < sizeof data - n && n + (size_t)m == size);
  run(data, size, error[0] != 0, error);
  if (!error[0]) {
    REQUIRE(strstr(out, "line 68 request+attempt\nrows 64\n"
                        "attempts complete seen=64 total=64\n"
                        "requests complete seen=64 total=64\n"
                        "settlements complete seen=0 total=0\n"
                        "projects complete seen=0 total=0\n"));
  }
}

static void controls(void) {
  /* This isolated test input exercises the review branch with made-up
     rows. Its output is discarded and is never a project observation. */
  const char review[] =
    "parley-measure-v1 review 2000-02-29T00:00Z 2000-03-01T00:00Z\n" FULL
    "2000-02-29T16:00Z test traffic 1 4 agent\n"
    "2000-02-29T19:00Z evidence traffic 1 4 agent\n"
    "2000-02-29T12:00Z evidence traffic 2 4 agent\n"
    "2000-02-29T19:00Z evidence traffic 1 4 agent\n"
    "2000-02-29T19:00Z evidence payments 1 settled\n"
    "2000-02-29T19:00Z evidence payments 9999 settled\n"
    "2000-02-29T19:00Z evidence adoption 1 4 used\n"
    "2000-03-01T00:00Z evidence adoption 2 5 used\n"
    "end 8\n";
  run(review, sizeof review - 1, 0, "");
  REQUIRE(!strcmp(out,
    "parley-measure-v1 review 2000-02-29T00:00Z 2000-03-01T00:00Z\n"
    "line 5 test\nline 6 request+attempt\nline 7 attempt 6\nline 8 duplicate 6\n"
    "line 9 settlement\nline 10 settlement\nline 11 project\nline 12 outside\n"
    "rows 8\nattempts complete seen=2 total=2\nrequests complete seen=1 total=1\n"
    "settlements complete seen=2 total=2\nprojects complete seen=1 total=1\n"));
  const char zero[] = START EMPTY;
  run(zero, sizeof zero - 1, 0, "");
  REQUIRE(!strcmp(out, HEADER "rows 0\nattempts complete seen=0 total=0\n"
    "requests complete seen=0 total=0\nsettlements complete seen=0 total=0\n"
    "projects complete seen=0 total=0\n"));
  const char gaps[] = HEADER "traffic missing\npayments partial\nadoption partial\n"
    PAID USE TWO;
  run(gaps, sizeof gaps - 1, 0, "");
  REQUIRE(!strcmp(out, HEADER "line 5 settlement\nline 6 project\nrows 2\n"
    "attempts missing seen=unknown total=unknown\nrequests missing seen=unknown total=unknown\n"
    "settlements partial seen=1 total=unknown\nprojects partial seen=1 total=unknown\n"));
}

/* File order determines the line references, never the totals. */
static void permutations(void) {
  const char *orders[] = {
    START AGENT USE PAID DATA "traffic 2 1 agent\n" DATA "adoption 2 1 used\n"
    AGENT USE PAID "end 8\n",
    START PAID USE AGENT DATA "adoption 2 1 used\n" DATA "traffic 2 1 agent\n"
    PAID USE AGENT "end 8\n",
    START DATA "traffic 2 1 agent\n" AGENT PAID USE AGENT PAID USE
    DATA "adoption 2 1 used\nend 8\n"
  };
  for (size_t i = 0; i < sizeof orders / sizeof orders[0]; ++i) {
    run(orders[i], strlen(orders[i]), 0, "");
    REQUIRE(strstr(out, "rows 8\nattempts complete seen=2 total=2\n"
                        "requests complete seen=1 total=1\n"
                        "settlements complete seen=1 total=1\n"
                        "projects complete seen=1 total=1\n"));
  }
}

int main(void) {
  invoke("", 0, 0, "", CHECK_LAWS);
  REQUIRE(strstr(out, "\"laws_discharged\":5},\"entries\":[],\"diagnostics\":[]}\n"));
  printf("S12 laws: %s", out);
  golden("probe/s11.measure", "test/s12/s11.golden");
  golden("test/s12/mixed.measure", "test/s12/mixed.golden");
  golden("test/s12/coverage.measure", "test/s12/coverage.golden");
  invoke("", 0, 2, "measure: usage\n", EXTRA_ARG);
  invoke("", 0, 2, "measure: input\n", NO_INPUT);
  invoke(START EMPTY, sizeof(START EMPTY) - 1, 2, "measure: output\n", NO_OUTPUT);
  controls();
  permutations();
  refusals();
  limits(64, 6, 3072, "");
  limits(64, 7, 3073, "measure: size\n");
  limits(65, 0, 3047, "measure: limit at line 69\n");
  printf("S12 measurement: 3 reports replayed twice, %u runs, %u refusals, %u assertions\n",
         runs, refused, checks);
  return 0;
}
