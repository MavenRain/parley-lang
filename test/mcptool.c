/* Drive the installed command over pipes. Each response must arrive
   before we send the next request. Only the test owns this directory. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define REQUEST_MAX (4u << 20)
#define RESPONSE_MAX (8u << 20)
static char dir[] = "build/mcp.XXXXXX";
static FILE *input, *output;
static char *line;
static size_t cap;
static unsigned checks, replies;
static pid_t server;

static void require(int ok, const char *label) {
  ++checks;
  if (!ok) {
    fprintf(stderr, "MCP failure after %u replies in %s: %s\n", replies, dir, label);
    exit(1);
  }
}

static void enter(void) {
  if (!freopen("stderr", "ab", stderr)) _exit(126);
}

static void start(const char *path) {
  int w[2], r[2];
  require(!pipe(w) && !pipe(r), "create pipes");
  server = fork();
  require(server >= 0, "start");
  if (!server) {
    enter();
    if (dup2(w[0], STDIN_FILENO) < 0 || dup2(r[1], STDOUT_FILENO) < 0) _exit(126);
    close(w[0]);
    close(w[1]);
    close(r[0]);
    close(r[1]);
    if (path) execl("../langc", "langc", "--db", path, "mcp", (char *)NULL);
    else execl("../langc", "langc", "mcp", (char *)NULL);
    _exit(127);
  }
  close(w[0]);
  close(r[1]);
  input = fdopen(w[1], "wb");
  output = fdopen(r[0], "rb");
  require(input && output, "streaming");
}

static void wait_success(pid_t pid) {
  int status;
  pid_t rc;
  do { rc = waitpid(pid, &status, 0); } while (rc < 0 && errno == EINTR);
  require(rc == pid && WIFEXITED(status) && !WEXITSTATUS(status), "clean exit");
}

static void finish(void) {
  if (input) require(!fclose(input), "end input");
  require(fgetc(output) == EOF && feof(output) && !ferror(output), "no extra protocol output");
  require(!fclose(output), "end output");
  wait_success(server);
}

static void receive(const char *want) {
  struct pollfd p = {fileno(output), POLLIN, 0};
  int rc;
  do { rc = poll(&p, 1, 30000); } while (rc < 0 && errno == EINTR);
  require(rc == 1, "response before EOF");
  ssize_t n = getline(&line, &cap, output);
  require(n > 1 && n <= RESPONSE_MAX + 1 && line[n-1] == '\n', "one bounded line");
  require((size_t)n == strlen(line) && !strncmp(line, "{\"jsonrpc\":\"2.0\",\"id\":", 22),
          "compact JSON-RPC envelope");
  ++replies;
  if (!strstr(line, want)) fprintf(stderr, "%.180s\n", line);
  require(strstr(line, want) != NULL, want);
}

static void question(const char *s, const char *want) {
  require(!ferror(input) && fputs(s, input) >= 0 && fputc('\n', input) != EOF && !fflush(input),
          "send request");
  receive(want);
}

static void call(const char *tool, const char *args, const char *want, int fault) {
  require(fprintf(input, "{\"jsonrpc\":\"2.0\",\"id\":%u,\"method\":\"tools/call\","
          "\"params\":{\"name\":\"%s\",\"arguments\":%s,\"_meta\":{\"private\":\"DROP_THIS\"}}}\n",
          replies+1, tool, args) > 0 && !fflush(input), "send tool arguments");
  receive(want);
  char id[48];
  snprintf(id, sizeof id, "\"id\":%u,\"result\":", replies);
  require(strstr(line, id) != NULL, "return id and tool result");
  require(!!strstr(line, "\"isError\":true") == fault, "tool disposition");
  require(!strstr(line, "DROP_THIS"), "no request metadata or diagnostic echo");
}

#define PING "{\"jsonrpc\":\"2.0\",\"id\":-7,\"method\":\"ping\"}"
#define PONG "\"id\":-7,\"result\":{}"
#define INITIALIZE "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"initialize\"," \
  "\"params\":{\"capabilities\":{},\"clientInfo\":{\"name\":\"fixture\",\"version\":\"1\"}," \
  "\"protocolVersion\":"
#define BAD_CALL "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":"
#define PROGRAM "def bot := Pi \"demo\" ReadOnly\n" \
  "def cap := limits (millis 12) (bytes 16) (bytes 8) 2 (millis 1)\n" \
  "def f : Unit -> Reply -> Option (Prod Prompt Unit) := fun s _ => some (pair (prompt \"p\") s)\n" \
  "def t := converse bot (prompt \"p\") cap 2 (dialog f unit)\n" \
  "def runIt := entry (inputLimits 0 (bytes 0)) (fun _ => then t (fun _ => done (exit \"水\" Success)))\n"

static void protocol(void) {
  const char *bad[] = {"", "{", "\"\\uD800\"", "[0,]", "{\"a\":0,\"\\u0061\":1}",
                       "{\"\xc0\x80\":1}", "{\"z\":01}", "[1e+]", "null null", "\"\x01\""};
  for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) question(bad[i], "\"code\":-32700");
  question("[]", "\"code\":-32600");
  question("{\"method\":\"ping\"}", "\"code\":-32600");
  question("{\"jsonrpc\":\"2.0\",\"method\":\"ping\",\"id\":1.5}", "\"code\":-32600");
  question("{\"jsonrpc\":\"2.0\",\"method\":\"ping\",\"id\":null}", "\"code\":-32600");
  question("{\"jsonrpc\":\"2.0\",\"method\":\"bogus\",\"id\":7}", "\"code\":-32601");
  question("{\"jsonrpc\":\"2.0\",\"method\":\"ping\",\"id\":\"\\ud83d\\udeb2\"}", "\"id\":\"🚲\"");
  question(INITIALIZE "\"2025-06-18\"}}", "\"protocolVersion\":\"2025-06-18\"");
  question(INITIALIZE "\"unknown\"}}", "\"protocolVersion\":\"2025-11-25\"");
  question("{\"jsonrpc\":\"2.0\",\"id\":0,\"method\":\"tools/list\"}", "\"tools\":[");
  const char *names[] = {"check","add","callers","type","dependents","find","rename","why","build"};
  const char *p = line;
  for (size_t i = 0; i < sizeof names / sizeof *names; ++i) {
    char key[64];
    snprintf(key, sizeof key, "\"name\":\"%s\"", names[i]);
    p = strstr(p, key);
    require(p != NULL && (p = strstr(p, "\"additionalProperties\":false")) != NULL, names[i]);
  }
  require(!strstr(p, "\"name\":"), "nine tools");
  question(BAD_CALL "{\"name\":\"ask\",\"arguments\":{}}}", "\"code\":-32602");
  question(BAD_CALL "{\"name\":\"type\",\"arguments\":[]}}", "\"code\":-32602");
  question(BAD_CALL "{\"name\":\"rename\",\"arguments\":{\"old\":\"a\"}}}", "\"code\":-32602");
  question(BAD_CALL "{\"name\":\"check\",\"arguments\":{\"source\":false}}}", "\"code\":-32602");
  question(BAD_CALL "{\"name\":\"build\",\"arguments\":{\"source\":\"\",\"path\":\"x\"}}}",
           "\"code\":-32602");
  question(BAD_CALL "{\"name\":\"add\",\"arguments\":{\"source\":\"\",\"db\":\"x\"}}}",
           "\"code\":-32602");
  fputs("{\"jsonrpc\":\"2.0\",\"method\":\"tools/call\",\"params\":{\"name\":\"add\","
        "\"arguments\":{\"source\":\"def ignoreMe := 100\"}}}\n", input);
  fputs("{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\r\n", input);
  question(PING "\r", PONG);
  for (int depth = 512; depth <= 513; ++depth) {
    for (int i = 0; i < depth; ++i) fputc('[', input);
    for (int i = 0; i < depth; ++i) fputc(']', input);
    question("", depth == 512 ? "-32600" : "-32700");
  }
  for (unsigned over = 0; over <= 1; ++over) {
    fputs(PING, input);
    for (size_t i = strlen(PING); i < REQUEST_MAX + over; ++i) fputc(' ', input);
    question("", over ? "\"code\":-32600" : PONG);
  }
  fputs(BAD_CALL "{\"name\":\"check\",\"arguments\":{\"source\":\"", input);
  for (unsigned i = 0; i <= 1048576u; ++i) fputc('x', input);
  question("\"}}}", "IO_SIZE");
  for (unsigned i = 0; i < 128; ++i) question(PING, PONG);
}

static void cli(int scan) {
  pid_t pid = fork();
  require(pid >= 0, "CLI child");
  if (!pid) {
    enter();
    if (!freopen("/dev/null", "wb", stdout)) _exit(126);
    if (scan) execl("../langc", "langc", "scan", "fixture.lang", "runIt", "server.mjs", (char *)NULL);
    else execl("../langc", "langc", "build", "fixture.lang", "--entry", "runIt",
               "-o", "cli.mjs", (char *)NULL);
    _exit(127);
  }
  wait_success(pid);
}

static void launcher(void) {
  /* Escape this closed fixture independently of the server. */
  char escaped[4096];
  char *p = escaped;
  for (const char *s = PROGRAM; *s; ++s) {
    if (*s == '"' || *s == '\n') *p++ = '\\';
    *p++ = *s == '\n' ? 'n' : *s;
  }
  *p = 0;
  char args[4352];
  snprintf(args, sizeof args, "{\"source\":\"%s\",\"entry\":\"runIt\\u0000X\"}", escaped);
  call("build", args, "USAGE", 1);
  snprintf(args, sizeof args, "{\"source\":\"%sdef another := runIt\\n\"}", escaped);
  call("build", args, "WASM_ENTRY", 1);
  snprintf(args, sizeof args, "{\"source\":\"%s\"}", escaped);
  call("build", args, "#!/opt/homebrew/bin/node", 0);
  char *implicit = strdup(strstr(line, "\"result\""));
  require(implicit != NULL, "implicit entry");
  snprintf(args, sizeof args, "{\"entry\":\"runIt\",\"source\":\"%s\"}", escaped);
  call("build", args, "#!/opt/homebrew/bin/node", 0);
  require(!strcmp(implicit, strstr(line, "\"result\"")), "same launcher with explicit entry");
  free(implicit);
  p = strstr(line, "#!/");
  require(p != NULL, "standalone launcher");
  int fd = open("server.mjs", O_WRONLY | O_CREAT | O_EXCL, 0700);
  FILE *out = fd < 0 ? NULL : fdopen(fd, "wb");
  require(out != NULL && !fchmod(fd, 0700), "create private result");
  while (*p && *p != '"') {
    int ch = (unsigned char)*p++;
    if (ch == '\\') {
      ch = (unsigned char)*p++;
      if (ch == 'n') ch = '\n';
      else if (ch == 't') ch = '\t';
      else if (ch == 'r') ch = '\r';
      else require(ch == '\\' || ch == '"', "canonical launcher escape");
    }
    if (fputc(ch, out) == EOF) require(0, "write test image");
  }
  require(*p == '"' && !fclose(out), "full launcher");
  out = fopen("fixture.lang", "wb");
  require(out && fputs(PROGRAM, out) >= 0 && !fclose(out), "write source fixture");
  cli(0);
  cli(1);
  FILE *a = fopen("server.mjs", "rb"), *b = fopen("cli.mjs", "rb");
  require(a && b, "open both images");
  int ch;
  while ((ch = fgetc(a)) != EOF)
    if (ch != fgetc(b)) require(0, "CLI and MCP launcher differ");
  require(!ferror(a) && fgetc(b) == EOF && !ferror(b) && !fclose(a) && !fclose(b),
          "identical launcher bytes");
  require(!unlink("fixture.lang") && !unlink("server.mjs") && !unlink("cli.mjs"), "remove images");
}

static void tool_calls(void) {
  const char *blocked =
    "{\"source\":\"def tint : Color := hcomp Color i0 (fun (i : I) => []) red\\n"
    "def machine := dialog (fun _ _ => none) tint\"}";
  call("check", blocked, "TASK_BOUND", 1);
  call("build", blocked, "TASK_BOUND", 1);
  call("check", "{\"source\":\"def baseNumber := 1\"}", "\"ok\\n\"", 0);
  call("check", "{\"source\":\"def nope := DROP_THIS\"}", "NAME_UNKNOWN", 1);
  call("check", "{\"source\":\"def x := baseNumber\"}", "NAME_UNKNOWN", 1);
  call("check", "{\"source\":\"def z := 1\\u0000def bad := 2\"}", "USAGE", 1);
  call("check", "{\"source\":\"def x : Path Nat 0 1 := refl\"}", "PATH_END", 1);
  call("why", "{\"code\":\"TASK_BOUND\"}", "TASK_BOUND", 0);
  require(strstr(line, "fuel") && strstr(line, "session") && strstr(line, "512 MiB"),
          "explain dialog resource checks");
  call("why", "{\"code\":\"TASK_SCOPE\"}", "watchDialog", 0);
  require(strstr(line, "closed data") && strstr(line, "dialog"), "state and summary scopes");
  call("why", "{\"code\":\"x\\u0000y\"}", "USAGE", 1);
  call("build", "{\"source\":\"def x := 0\",\"entry\":\"x\"}", "WASM_ENTRY", 1);
  call("build", "{\"source\":\"def z := DROP_THIS\",\"entry\":\"z\"}", "NAME_UNKNOWN", 1);
  launcher();
  require(access("mcp.db", F_OK) && errno == ENOENT, "no database on check, why or build");
  call("add", "{\"source\":\"def x := DROP_THIS\"}", "NAME_UNKNOWN", 1);
  call("add", "{\"source\":\"-- DROP_THIS\\ndef baseNumber := 1\\ndef nextNumber := baseNumber\\n"
       "def proofHere : Path Nat nextNumber 1 := refl\"}", "checked", 0);
  call("callers", "{\"target\":\"baseNumber\"}", "nextNumber", 0);
  require(!strstr(line, "proofHere"), "direct edge only");
  call("dependents", "{\"target\":\"baseNumber\"}", "proofHere", 0);
  call("find", "{\"signature\":\"Nat\"}", "baseNumber", 0);
  require(strstr(line, "nextNumber") && !strstr(line, "proofHere") && !strstr(line, "ignoreMe"),
          "signature matches and ignored notification");
  call("type", "{\"target\":\"baseNumber\"}", "Nat", 0);
  char *before = strdup(strstr(line, "\"result\""));
  require(before != NULL, "capture pre-update key");
  call("add", "{\"source\":\"def baseNumber := 2\\ndef leak := 1\"}", "PATH_END", 1);
  call("type", "{\"target\":\"baseNumber\"}", "Nat", 0);
  require(!strcmp(before, strstr(line, "\"result\"")), "failed update preserved original key");
  free(before);
  call("type", "{\"target\":\"leak\"}", "DB_MISSING", 1);
  call("rename", "{\"old\":\"baseNumber\",\"new\":\"changed\\u0000more\"}", "USAGE", 1);
  call("type", "{\"target\":\"changed\"}", "DB_MISSING", 1);
  call("rename", "{\"old\":\"baseNumber\",\"new\":\"nextNumber\"}", "isError", 1);
  call("rename", "{\"new\":\"newNumber\",\"old\":\"baseNumber\"}", "true", 0);
  call("type", "{\"target\":\"baseNumber\"}", "DB_MISSING", 1);
  call("callers", "{\"target\":\"newNumber\"}", "nextNumber", 0);
  call("dependents", "{\"target\":\"newNumber\"}", "proofHere", 0);
  call("callers", "{\"target\":\"absent\"}", "DB_MISSING", 1);
  call("dependents", "{\"target\":\"absent\"}", "DB_MISSING", 1);
  call("find", "{\"signature\":\"?\"}", "isError", 1);
  call("type", "{\"target\":\"nextNumber\"}", "Nat", 0);
  call("add", "{\"source\":\"def newNumber := 2\\ndef proofHere : Path Nat nextNumber 2 := refl\"}",
       "checked", 0);
  call("check", "{\"source\":\"def z := newNumber\"}", "NAME_UNKNOWN", 1);
  call("add", "{\"source\":\"def tint := red\\ndef machine := dialog (fun _ _ => none) tint\"}",
       "checked", 0);
  call("type", "{\"target\":\"machine\"}", "Dialog", 0);
  before = strdup(strstr(line, "\"result\""));
  require(before != NULL, "capture dialog key");
  call("add", "{\"source\":\"def tint : Color := hcomp Color i0 (fun (i : I) => []) red\\n"
       "def notStored := 1\"}", "TASK_BOUND", 1);
  call("type", "{\"target\":\"machine\"}", "Dialog", 0);
  require(!strcmp(before, strstr(line, "\"result\"")), "failed guard update preserved dialog key");
  free(before);
  call("type", "{\"target\":\"notStored\"}", "DB_MISSING", 1);
  call("check", "{\"source\":\"def z := 0\"}", "ok", 0);
}

int main(void) {
  require(mkdtemp(dir) != NULL, "private directory");
  signal(SIGPIPE, SIG_IGN);
  int cwd = open(".", O_RDONLY | O_CLOEXEC);
  require(cwd >= 0 && !chdir(dir), "enter scratch");
  start("mcp.db");
  protocol();
  tool_calls();
  require(fputs(PING, input) >= 0 && !fclose(input), "last line has no LF");
  input = NULL;
  receive(PONG);
  finish();
  start("mcp.db");
  call("type", "{\"target\":\"newNumber\"}", "Nat", 0);
  finish();
  start(NULL);
  question(PING, PONG);
  call("add", "{\"source\":\"def standalone := 3\"}", "checked", 0);
  call("type", "{\"target\":\"newNumber\"}", "DB_MISSING", 1);
  finish();
  struct stat st;
  require(!stat("stderr", &st) && !st.st_size, "no diagnostics on stderr");
  FILE *file = fopen("mcp.db", "rb");
  require(file != NULL, "database exists");
  const char *sentinel = "DROP_THIS";
  size_t match = 0;
  int c;
  while ((c = fgetc(file)) != EOF) {
    match = c == sentinel[match] ? match+1 : (size_t)(c == sentinel[0]);
    if (!sentinel[match]) require(0, "no private metadata, comment or raw fault in store");
  }
  require(!ferror(file) && !fclose(file), "read committed database");
  require(!unlink("mcp.db") && !unlink("parley.db") && !unlink("stderr"), "remove scratch");
  require(!fchdir(cwd) && !close(cwd) && !rmdir(dir), "no extra data or sidecars");
  free(line);
  printf("S8 MCP: %u productive replies, %u assertions, zero live calls\n", replies, checks);
  return 0;
}
