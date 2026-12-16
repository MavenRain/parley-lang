/* Compare executable entries with the independent S5 normalizer and
   scheduler. No expected result is computed from the Wasm program. */
#include "front/check.h"
#include "front/front.h"
#include "front/mock.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define NODE "/opt/homebrew/bin/node"
#define DENO "/opt/homebrew/bin/deno"
#define CLI "build/langc"
#define CASES "test/s6/workflows.lang"
#define EDGE "test/s6/boundaries.lang"
#define ENTRY "test/s5/entry.lang"
#define COUNT(xs) (sizeof(xs) / sizeof((xs)[0]))
#define RUN(code, ...) invoke(code, (const char *[]){__VA_ARGS__, NULL})

static Arena arena;
static Machine m;
static Diag diag;
static FILE *vectors;
static char dir[] = "build/workflows.XXXXXX";
static char out[256], err[256], raw[256], input[256];
static char modules[80][256];
static unsigned images, calls, worlds, assertions;
static const char *file, *target;
static const char *const programs[] = {
  "lRace", "rRace", "otherRace", "lTriple", "rTriple", "lPair", "rPair",
  "lSwap", "rSwap", "lDup", "rDup", "same", "lSeq", "rSeq",
  "leftUnit", "applied", "rightUnit", "bothL", "bothR", "single",
  "quick", "pureRace", "pureSwap", "pureAssocL", "pureAssocR",
  "zeroOffset", "next", "seen",
  "expiry", "full", "stream", "scoped", "countsEntry", "otherCounts"
};
static const char *const boundary[] = {
  "full", "writes", "literal", "echo", "query", "reader", "lazy", "limit"
};
static const char *const previous[] = {"start", "emptyCostsMore", "echo", "each", "maxEcho"};

static void check(int ok, const char *label) {
  ++assertions;
  if (ok) return;
  fprintf(stderr, "S6 failure at %s/%s, case %u, %s (%s)\n",
          file ? file : "-", target ? target : "-", calls, label, dir);
  if (diag.set) diag_print(&diag, stderr);
  exit(1);
}

static void path(char *dst, const char *base) {
  int n = snprintf(dst, 256, "%s/%s", dir, base);
  check(n > 0 && n < 256, "file name");
}

static size_t read_bytes(const char *name, char *buf, size_t cap) {
  FILE *f = fopen(name, "rb");
  check(f != NULL, "read fixture");
  size_t n = fread(buf, 1, cap, f);
  check(n < cap && !ferror(f) && !fclose(f), "complete fixture");
  buf[n] = 0;
  return n;
}

static void invoke(int expected, const char *const *args) {
  pid_t pid = fork();
  check(pid >= 0, "fork");
  if (!pid) {
    int a = open(out, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    int b = open(err, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (a < 0 || b < 0 || dup2(a, 1) < 0 || dup2(b, 2) < 0) _exit(125);
    close(a);
    close(b);
    execv(args[0], (char *const *)args);
    _exit(126);
  }
  int status = 0;
  pid_t got;
  do got = waitpid(pid, &status, 0); while (got < 0 && errno == EINTR);
  if (got == pid && WIFEXITED(status) && WEXITSTATUS(status) == expected) return;
  for (unsigned i = 0; args[i]; ++i) fprintf(stderr, "%s ", args[i]);
  char buf[4096];
  FILE *f = fopen(err, "rb");
  if (f) {
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = 0;
    fprintf(stderr, "\n%s\n", buf);
    fclose(f);
  }
  check(0, "unexpected command status");
}

static void exact(const char *name, const char *expected, size_t len) {
  char buf[4096];
  check(read_bytes(name, buf, sizeof buf) == len && !memcmp(buf, expected, len), expected);
}

static void refused(const char *program, const char *entry, const char *code) {
  char dest[256], buf[4096];
  path(dest, "refused.mjs");
  file = program;
  target = entry;
  if (entry) RUN(1, CLI, "build", program, "--entry", entry, "-o", dest);
  else RUN(1, CLI, "build", program, "-o", dest);
  exact(out, "", 0);
  check(read_bytes(err, buf, sizeof buf) && strstr(buf, code), code);
  check(access(dest, F_OK) != 0 && errno == ENOENT, "no file for a refusal");
}

static void compile(const char *path_in, const char *prefix, const char *const *names, size_t count) {
  file = path_in;
  for (size_t j = 0; j < count; ++j) {
    target = names[j];
    char name[128];
    int n = snprintf(name, sizeof name, "%s%s.mjs", prefix, target);
    check(images < COUNT(modules) && n > 0 && (size_t)n < sizeof name, "image name");
    char *dest = modules[images++];
    path(dest, name);
    RUN(0, CLI, "build", file, "--entry", target, "-o", dest);
    exact(out, "", 0);
    exact(err, "", 0);
    /* Check exactly what was published. The gate alone extracts a
       temporary module for the two independent WABT tools. */
    RUN(0, CLI, "scan", file, target, dest, "--bytes");
    check(!rename(out, raw), "checked module bytes");
    RUN(0, "/opt/homebrew/bin/wasm-validate", raw);
    RUN(0, "/opt/homebrew/bin/wasm-objdump", "-x", "-d", raw);
    static char dump[8 << 20];
    read_bytes(out, dump, sizeof dump);
    check(strstr(dump, "parley.start") && strstr(dump, "parley.wait") &&
          strstr(dump, "parley.read") && strstr(dump, "parley.cancel") &&
          strstr(dump, "parley.workflow") && strstr(dump, "|   loop\n") &&
          !strstr(dump, "unreachable") && !strstr(dump, "call_indirect") &&
          !strstr(dump, "memory.grow"), "workflow disassembly");
    check(!unlink(raw), "remove gate extraction");
  }
}

static void publication(void) {
  char name[256], raw_out[256], why[512];
  const char *solo = "test/s6/solo.lang";
  file = solo;
  target = "main";
  path(name, "only.mjs");
  path(raw_out, "unexpected.wasm");
  RUN(0, CLI, "check", solo);
  RUN(1, CLI, "build", solo, "--entry", target, "-o", raw_out);
  check(read_bytes(err, why, sizeof why) && strstr(why, "WASM_ENTRY"), "no raw workflow");
  check(access(raw_out, F_OK) != 0 && errno == ENOENT, "no sidecar");
  RUN(0, CLI, "build", solo, "-o", name);
  RUN(0, CLI, "scan", solo, target, name);
  exact(out, "ok\n", 3);
  static char buf[1 << 20];
  size_t len = read_bytes(name, buf, sizeof buf);
  const char *sum = strstr(buf, "const moduleSHA384 = '");
  const char *body = strstr(buf, "const wasmBase64 = '");
  struct stat mode;
  check(sum && body && len > 256 &&
        !strncmp(buf, "#!/opt/homebrew/bin/node --experimental-wasm-jspi\n",
                 sizeof "#!/opt/homebrew/bin/node --experimental-wasm-jspi\n" - 1) &&
        stat(name, &mode) == 0 && (mode.st_mode & 0777) == 0700, "bundle framing");
  mode_t bad_modes[] = {0777, 0644};
  for (size_t i = 0; i < COUNT(bad_modes); ++i) {
    check(!chmod(name, bad_modes[i]), "chmod mutant");
    RUN(1, CLI, "scan", solo, target, name, "--bytes");
    exact(out, "", 0);
    check(read_bytes(err, why, sizeof why) && strstr(why, "WASM_SCAN"), "mode scan refusal");
  }
  check(!chmod(name, 0700), "restore executable mode");
  RUN(0, CLI, "scan", solo, target, name);
  exact(out, "ok\n", 3);
  size_t positions[] = {0, 24, (size_t)(body - buf), (size_t)(body - buf) + 24,
                        (size_t)(sum - buf) + 23, len - 2};
  for (size_t i = 0; i < COUNT(positions) + 2; ++i) {
    FILE *dest = fopen(name, "wb");
    check(dest != NULL, "mutation open");
    size_t n = len;
    if (i < COUNT(positions)) buf[positions[i]] ^= 1;
    else if (i == COUNT(positions)) --n;
    else ++n;
    check(fwrite(buf, 1, n, dest) == n && !fclose(dest), "mutated executable");
    if (i < COUNT(positions)) buf[positions[i]] ^= 1;
    RUN(1, CLI, "scan", solo, target, name, "--bytes");
    exact(out, "", 0);
    check(read_bytes(err, why, sizeof why) && strstr(why, "WASM_SCAN"), "scan refusal");
  }
  check(!unlink(name), "remove mutant");
}

static const char *group;
static void load_program(const char *source, const char *prefix) {
  if (file && m.defs) arena_release(&arena);
  memset(&m, 0, sizeof m);
  file = source;
  group = prefix;
  diag_init(&diag);
  arena_init(&arena, (size_t)1 << 30);
  char *text;
  size_t n;
  DeclList decls = {0};
  check(read_source(&arena, source, &text, &n, &diag) &&
        front_load(&arena, source, text, n, &decls, &diag) &&
        check_program(&arena, &decls, &m, &diag), "source program");
}

static void hex(const char *data, size_t n) {
  const char *digits = "0123456789abcdef";
  fputc('\t', vectors);
  for (size_t j = 0; j < n; ++j) {
    unsigned b = (unsigned char)data[j];
    fputc(digits[b >> 4], vectors);
    fputc(digits[b & 15], vectors);
  }
}

static void sample(const char *name, const char *w, int argc, char **argv) {
  target = name;
  unsigned id = 0;
  while (id < m.def_count &&
         (m.defs[id].origin != ORIGIN_PROGRAM || strcmp(name, m.defs[id].name))) ++id;
  check(id < m.def_count && task_entry(&m, m.defs[id].type), "B8 entry");
  TaskBudget b;
  MockReport r;
  check(task_budget(&m, id, &b) && b.wall_ms &&
        mock_run(&m, id, &b, w, strlen(w), argc, argv, &r), "source oracle");
  const Value *v = r.result;
  check(val_is(v, OP_CTOR) && v->argc == 2 && v->args[0]->kind == VAL_TEXT &&
        val_is(v->args[1], OP_CTOR), "typed exit");
  const Value *s = v->args[1];
  uint32_t tag = s->inst - m.families[m.ctors[s->inst].family].first_ctor;
  check(tag <= 1 && r.started == r.cancelled + r.terminals &&
        r.started <= b.prompts && r.charged_ms <= b.wall_ms, "oracle envelope");
  fprintf(vectors, "%s%s\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u", group, name,
          b.prompts, b.wall_ms, tag, r.started, r.events, r.terminals, r.cancelled,
          r.finished, r.stamp, r.settled);
  hex(v->args[0]->text.data, v->args[0]->text.len);
  hex(r.preview.data, r.preview.len);
  hex(w, strlen(w));
  for (int i = 0; i < argc; ++i) hex(argv[i], strlen(argv[i]));
  fputc('\n', vectors);
  ++calls;
}

static void plain(const char *name, const char *world) {
  sample(name, world, 0, NULL);
}

static void fields(const char *name, const char *world, int n) {
  char *args[] = {"", ""};
  for (int j = 0; j < n; ++j) sample(name, world, j, args);
}

static void grid(void) {
  const unsigned ids[][3] = {{4,8,9},{4,9,8},{8,4,9},{8,9,4},{9,4,8},{9,8,4}};
  const char *ok[] = {"okA", "okB", "exact"};
  const char *fault[] = {"refused", "denied", "broken"};
  for (unsigned p = 0; p < COUNT(ids); ++p) {
    const unsigned *i = ids[p];
    for (unsigned t = 0; t < 27; ++t) {
      load_program(CASES, "");
      for (unsigned mask = 0; mask < 8; ++mask) {
        char world[256];
        int n = snprintf(world, sizeof world,
          "turn %u bot c 99\nturn %u bot a 99\nturn %u bot b 99\n"
          "at %u %u %s\nat %u %u %s\nat %u %u %s\n",
          i[2], i[0], i[1], i[1], t / 3 % 3, mask & 2 ? fault[1] : ok[1],
          i[0], t % 3, mask & 1 ? fault[0] : ok[0], i[2], t / 9, mask & 4 ? fault[2] : ok[2]);
        check(n > 0 && (size_t)n < sizeof world, "grid world");
        ++worlds;
        plain("lRace", world);
        plain("rRace", world);
        plain("otherRace", world);
        fields("lTriple", world, 3);
        fields("rTriple", world, 3);
        fields("lPair", world, 2);
        fields("rPair", world, 2);
        plain("lSwap", world);
        plain("rSwap", world);
      }
    }
  }
  check(worlds == 1296 && calls == 15 * worlds, "entire S5 grid");
}

static void focused(void) {
  load_program(CASES, "");
  /* Transport the declaration order with the two equal requests. */
  const char *d = "turn 31 bot a 9\nturn 19 bot a 10\nat 31 3 okA\nat 19 3 denied\n";
  fields("lDup", d, 2);
  fields("rDup", "turn 19 bot a 10\nturn 31 bot a 9\nat 31 3 okA\nat 19 3 denied\n", 2);
  plain("same", d);
  const char *ab = "turn 10 bot a 8\nturn 2 bot b 1\nat 10 3 okA\nat 2 0 denied\n";
  plain("zeroOffset", "turn 10 bot a 0\nturn 2 bot b 0\nturn 5 bot c 0\n"
                      "at 10 3 okA\nat 2 0 denied\nat 5 3 broken\n");
  plain("leftUnit", ab);
  plain("applied", ab);
  plain("rightUnit", ab);
  plain("bothL", ab);
  plain("bothR", ab);
  plain("single", ab);
  plain("quick", ab);
  plain("pureRace", "");
  plain("pureSwap", "");
  plain("pureAssocL", "");
  plain("pureAssocR", "");
  const char *chain[] = {
    "turn 31 bot a 0\nturn 2 bot b 9\nturn 33 bot c 9\nat 31 3 okA\nat 2 0 denied\nat 33 0 okB\n",
    "turn 31 bot a 0\nturn 33 bot c 9\nturn 2 bot b 9\nat 31 3 denied\nat 33 0 okB\nat 2 0 broken\n",
    "turn 31 bot a 0\nturn 7 bot b 9\nturn 2 bot b 9\nat 31 3 okA\nat 7 0 okB\nat 2 0 broken\n",
    "turn 31 bot a 0\nturn 7 bot c 9\nturn 2 bot c 9\nat 31 3 broken\nat 7 1 denied\nat 2 0 broken\n"
  };
  for (unsigned j = 0; j < COUNT(chain); ++j) {
    plain("lSeq", chain[j]);
    plain("rSeq", chain[j]);
  }
  plain("next", "turn 1 bot a 0\nturn 2 bot valueQ 0\nat 1 2 okA\nat 2 1 denied\n");
  plain("seen", "turn 2 bot a 0\nturn 3 bot b 10\nturn 1 bot b 10\n"
                "at 2 1 okA\nat 3 1 broken\nat 1 0 exact\n");
  const char *names[] = {"okA", "okB", "exact", "large", "measured", "refused", "timed", "over",
    "limited", "denied", "unavailable", "cancelled", "broken", "malformed", "lost", "process", "unknown"};
  for (size_t j = 0; j < COUNT(names); ++j) {
    char w[256];
    snprintf(w, sizeof w, "turn 4294967295 bot a 4\nat 4294967295 9 %s\n", names[j]);
    plain("single", w);
    if (j < 5) {
      fields("countsEntry", w, 3);
      plain("otherCounts", w);
    }
  }
  char stream[512];
  read_bytes("test/s5/stream.world", stream, sizeof stream);
  plain("stream", stream);
  plain("scoped", "turn 9 bot a 9\nturn 4 bot b 9\nat 9 0 d1\nat 4 1 replaced\n"
                  "at 9 2 d2\nat 4 2 tool\nat 4 3 broken\nat 9 3 okA\n");
  plain("stream", "turn 1 bot a 99\nat 1 0 d1\nat 1 0 replaced\nat 1 0 d2\nat 1 1 okB\n");
  plain("stream", "turn 1 bot a 0\nat 1 1 exactEvent\nat 1 1 okA\n");
  plain("stream", "turn 1 bot a 99\nat 1 1 wide\nat 1 1 okA\n");
  plain("stream", "turn 1 bot a 99\nat 1 1 d1\nat 1 1 d2\nat 1 1 d2\n"
                  "at 1 1 d2\nat 1 1 emptyDelta\nat 1 2 okA\n");
  plain("expiry", "turn 1 bot a 1\nat 1 0 emptyDelta\nat 1 1 okA\n");
  plain("single", "turn 1 bot a 8\nat 1 10 okA\nat 1 10 denied\n");
  plain("single", "turn 1 bot a 4294967295\n");
  plain("single", "turn 1 bot a 0\nat 1 4294967295 okA\n");

  static char w[100000];
  size_t len = (size_t)snprintf(w, sizeof w, "turn 1 bot a 9\n");
  for (unsigned i = 0; i < 4096; ++i) {
    int k = snprintf(w + len, sizeof w - len, "at 1 0 emptyDelta\n");
    check(k > 0 && (size_t)k < sizeof w - len, "notice vector");
    len += (size_t)k;
  }
  strcpy(w + len, "at 1 1 okA\n");
  plain("full", w);
  strcpy(w + len, "at 1 1 d1\nat 1 2 okB\n");
  plain("full", w);
  load_program(EDGE, "edge-");
  len = 0;
  for (unsigned i = 1; i <= 64; ++i) {
    int k = snprintf(w + len, sizeof w - len, "turn %u bot a 100\n", 65u - i);
    check(k > 0 && (size_t)k < sizeof w - len, "slot vector");
    len += (size_t)k;
  }
  plain("full", w);
  plain("limit", "turn 1 bot a 0\n");
  plain("writes", "turn 1 writer a 0\nat 1 0 final\n");
  plain("literal", "");
  char *arg[] = {"A"};
  sample("query", "turn 1 bot a 0\nturn 2 bot a 0\nat 1 0 deny\nat 2 0 final\n", 1, arg);
  sample("query", "turn 1 bot a 0\nat 1 1 final\n", 1, arg);
  char *texts[] = {"", "A", "水", "水x", "🚲"};
  for (unsigned i = 0; i < COUNT(texts); ++i) {
    sample("reader", "", 1, &texts[i]);
    sample("lazy", "", 1, &texts[i]);
  }
  load_program(ENTRY, "s5-");
  char table[512];
  read_bytes("test/s5/two-inputs.world", table, sizeof table);
  char *pair[] = {"go", "go"};
  sample("each", table, 2, pair);
  sample("each", table, 1, pair);
  plain("each", "");
  plain("start", table);
  plain("emptyCostsMore", table);
  sample("emptyCostsMore", "", 1, pair);
  sample("echo", "", 2, pair);
  plain("start", "turn 1 agent question 0\nat 1 1 failure\n");
  static char big[65537];
  memset(big, 'a', sizeof big - 1);
  char *max[64];
  for (unsigned j = 0; j < 64; ++j) max[j] = big;
  sample("maxEcho", "", 64, max);
  arena_release(&arena);
}

static void invoke_unwritable_stdout(int expected, const char *const *args) {
  int p[2];
  check(!pipe(p), "pipe");
  pid_t pid = fork();
  check(pid >= 0, "fork");
  if (!pid) {
    int b = open(err, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    close(p[0]);
    if (b < 0 || dup2(p[1], 1) < 0 || dup2(b, 2) < 0) _exit(125);
    close(p[1]);
    close(b);
    execv(args[0], (char *const *)args);
    _exit(126);
  }
  close(p[0]);
  close(p[1]);
  int status = 0;
  pid_t got;
  do got = waitpid(pid, &status, 0); while (got < 0 && errno == EINTR);
  check(got == pid && WIFEXITED(status) && WEXITSTATUS(status) == expected, "output failure exit");
}

static void launcher(void) {
  file = CASES;
  target = "lRace";
  const char *race = modules[0], *world = "test/s5/tie.world";
  RUN(2, NODE, race, "--mock", world);
  exact(out, "", 0);
  exact(err, "NoJspi\n", 7);
  const char *bounds = "P=3 W=20059ms\n";
  RUN(1, NODE, "--experimental-wasm-jspi", race, "--mock", world);
  exact(out, "Denied", 6);
  exact(err, bounds, strlen(bounds));
  RUN(2, NODE, "--experimental-wasm-jspi", race, "--mock", "test/s5/missing.world");
  exact(out, "", 0);
  exact(err, "MockWorld\n", 10);
  char allow[320];
  snprintf(allow, sizeof allow, "--allow-read=%s,test/s5", dir);
  RUN(1, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow, race, "--mock", world);
  exact(out, "Denied", 6);
  exact(err, bounds, strlen(bounds));
  RUN(2, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow, race, "--mock", "test/s5/missing.world");
  exact(out, "", 0);
  exact(err, "MockWorld\n", 10);
  char allow_only[320];
  snprintf(allow_only, sizeof allow_only, "--allow-read=%s", dir);
  RUN(2, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow_only, race, "--mock", world);
  exact(out, "", 0);
  exact(err, "Denied\n", 7);
  char entry[256];
  path(entry, "s5-each.mjs");
  RUN(0, NODE, "--experimental-wasm-jspi", entry, "--mock", "test/s5/two-inputs.world", "go", "go");
  exact(out, "complete", 8);
  const char *two = "P=2 W=20050ms\n";
  exact(err, two, strlen(two));
  RUN(2, NODE, "--experimental-wasm-jspi", entry, "--mock", "test/s5/two-inputs.world", "go", "12345");
  exact(out, "", 0);
  exact(err, "InputLimit\n", 11);
  RUN(2, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow, entry, "--mock", "test/s5/two-inputs.world", "go", "12345");
  exact(out, "", 0);
  exact(err, "InputLimit\n", 11);
  path(entry, "edge-literal.mjs");
  RUN(0, NODE, "--experimental-wasm-jspi", entry);
  exact(out, "hi\0水\n🚲", sizeof "hi\0水\n🚲" - 1);
  RUN(0, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow, entry);
  exact(out, "hi\0水\n🚲", sizeof "hi\0水\n🚲" - 1);
  const char *out_fail = "P=0 W=20002ms\nOutputFailure\n";
  invoke_unwritable_stdout(3, (const char *[]){NODE, "--experimental-wasm-jspi", entry, NULL});
  exact(err, out_fail, strlen(out_fail));
  invoke_unwritable_stdout(3, (const char *[]){DENO, "run", "--no-config", "--no-lock",
      "--no-remote", "--cached-only", "--no-prompt", allow, entry, NULL});
  exact(err, out_fail, strlen(out_fail));

  RUN(0, NODE, "--experimental-wasm-jspi", "--unhandled-rejections=strict",
      "test/workflow.mjs", dir);
  char reply[4096];
  read_bytes(out, reply, sizeof reply);
  printf("%s", reply);
  char count[96];
  snprintf(count, sizeof count, "%u comparisons, 0 mismatches, 0 traps", calls);
  check(strstr(reply, count) != NULL, "Node comparisons");
  snprintf(allow, sizeof allow, "--allow-read=%s,test/s5,test/s6-stall.mjs", dir);
  RUN(0, DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
      "--no-prompt", allow, "test/workflow.mjs", dir);
  read_bytes(out, reply, sizeof reply);
  printf("%s", reply);
  check(strstr(reply, count) != NULL, "Deno comparisons");
}

int main(void) {
  check(mkdtemp(dir) != NULL, "temporary directory");
  path(out, "out");
  path(err, "err");
  path(raw, "gate.wasm");
  path(input, "cases.tsv");
  publication();
  refused(CASES, NULL, "WASM_ENTRY");
  refused(CASES, "race", "WASM_ENTRY");
  refused(CASES, "unknownEntry", "WASM_ENTRY");
  refused("test/s6/time.lang", NULL, "WASM_DEADLINE");
  refused("test/s6/memory.lang", NULL, "WASM_RESERVE");
  refused("test/s6/demand.lang", NULL, "REFUSE_RESIDUAL");
  compile(CASES, "", programs, COUNT(programs));
  compile(EDGE, "edge-", boundary, COUNT(boundary));
  compile(ENTRY, "s5-", previous, COUNT(previous));
  vectors = fopen(input, "wb");
  check(vectors != NULL, "vectors");
  grid();
  focused();
  check(!ferror(vectors) && !fclose(vectors), "close vectors");
  printf("S6: %u modules, %u grid worlds, %u oracle results\n", images, worlds, calls);
  launcher();
  for (unsigned i = 0; i < images; ++i) check(!unlink(modules[i]), "remove test bundle");
  check(!unlink(out) && !unlink(err) && !unlink(input) && !rmdir(dir), "no sidecars");
  printf("S6: %u C assertions, 0 failures\n", assertions);
  return 0;
}
