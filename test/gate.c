/* Integration tests for the TinyCC compiler. Drive the real CLI, capture
   the two streams separately and compare only successful, typed results.
   No shell, network, SDK, database, or live model is used. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ir.h"
#include "front/check.h"
#include "front/data.h"
#include "front/front.h"

#ifndef LANGC
#define LANGC "build/langc"
#endif
#define NODE "/opt/homebrew/bin/node"
#define DENO "/opt/homebrew/bin/deno"
#define HOST "test/run-wasm.mjs"
#define ENTRIES "examples/entries.lang"
#define MAX_LINE 4096u
#define MAX_FILES 256u
#define MAX_IO (8u << 20)

static char dir[] = "build/gate-XXXXXX";
static char output[128], errors[128], source[128], binary[128], input[128], expected[128];
static char out[MAX_IO], err[MAX_LINE * 4];
static unsigned failures, modules, comparisons, mismatches, traps, rejected, bad_inputs;
static unsigned examples, focused, evaluations, normalizations, tables, divides, accesses, loops;
static const char *current;

static void failure(const char *why) {
  fprintf(stderr, "FAIL %s: %s\n", current, why);
  ++failures;
}

static void must(int condition, const char *why) {
  if (!condition) {
    fprintf(stderr, "gate: %s (%s)\n", why, strerror(errno));
    exit(2);
  }
}

static FILE *open_file(const char *path, const char *mode) {
  FILE *f = fopen(path, mode);
  must(f != NULL, path);
  return f;
}

static void close_file(FILE *f) {
  int ok = !ferror(f);
  must(fclose(f) == 0 && ok, "test file I/O");
}

static void read_file(const char *path, char *buf, size_t cap) {
  FILE *f = open_file(path, "rb");
  size_t n = fread(buf, 1, cap, f);
  must(n < cap && !memchr(buf, 0, n), "invalid or truncated output");
  buf[n] = 0;
  close_file(f);
}

static void path(char *buf, size_t cap, const char *base, const char *leaf) {
  int n = snprintf(buf, cap, "%s/%s", base, leaf);
  must(n > 0 && (size_t)n < cap, "path too long");
}

static int run(const char *const *argv, const char *in) {
  int status;
  pid_t pid, done;
  fflush(NULL);
  pid = fork();
  must(pid >= 0, "fork");
  if (pid == 0) {
    if (!freopen(in ? in : "/dev/null", "rb", stdin) ||
        !freopen(output, "wb", stdout) || !freopen(errors, "wb", stderr)) _exit(126);
    execv(argv[0], (char *const *)argv);
    _exit(127);
  }
  do { done = waitpid(pid, &status, 0); } while (done == -1 && errno == EINTR);
  must(done == pid, "waitpid");
  read_file(output, out, sizeof out);
  read_file(errors, err, sizeof err);
  if (!WIFEXITED(status)) {
    fprintf(stderr, "child signal %d\n", WTERMSIG(status));
    return 128;
  }
  return WEXITSTATUS(status);
}

static int success(const char *const *args, const char *in) {
  int status = run(args, in);
  if (status == 0 && !*err) return 1;
  fprintf(stderr, "exit %d, stderr %.500s\n", status, err);
  failure(args[0]);
  return 0;
}

#define RUN(...) run((const char *const[]){__VA_ARGS__, NULL}, NULL)
#define OK(...) success((const char *const[]){__VA_ARGS__, NULL}, NULL)

static void refuse(int status, int wanted, const char *code, const char *name) {
  char prefix[512];
  snprintf(prefix, sizeof prefix, "langc: %s: %s%s", code, name ? name : "", name ? ": " : "");
  if (status != wanted || *out || strncmp(err, prefix, strlen(prefix))) {
    fprintf(stderr, "wanted exit %d, %s got exit %d, stdout %.150s, stderr %.300s\n",
            wanted, prefix, status, out, err);
    failure("wrong refusal");
  }
}

/* A program the checker rejects must never cross another surface. */
static void negative(const char *file, const char *code) {
  current = file;
  refuse(RUN(LANGC, "check", file), 1, code, NULL);
  if (strstr(file, "bad-refl.lang") &&
      strcmp(err, "langc: PATH_END: wrong: the path at i1 is 1201, but the type needs 1200\n"))
    failure("missing endpoint or wrong normal forms");
  refuse(RUN(LANGC, "eval", file, "bad"), 1, code, NULL);
  refuse(RUN(LANGC, "ir", file), 1, code, NULL);
  refuse(RUN(LANGC, "abi", file), 1, code, NULL);
  if (access(binary, F_OK) == 0) must(unlink(binary) == 0, binary);
  refuse(RUN(LANGC, "build", file, "-o", binary), 1, code, NULL);
  if (!access(binary, F_OK)) failure("artifact from refused program");
  printf("refused %s %s\n", file, code);
  ++rejected;
}

static size_t split(char *s, const char **words, size_t max) {
  size_t n = 0;
  char *p = strtok(s, " \n");
  while (p) {
    must(n + 1u < max, "too many arguments");
    words[n++] = p;
    p = strtok(NULL, " \n");
  }
  words[n] = NULL;
  return n;
}

static int decimal(const char *s) {
  uint64_t n = 0;
  if (!*s || (*s == '0' && s[1])) return 0;
  while (*s) {
    unsigned digit = (unsigned)(unsigned char)*s++ - '0';
    if (digit > 9 || n > (UINT64_MAX - digit) / 10u) return 0;
    n = n * 10u + digit;
  }
  return 1;
}

static int result(const char *s, const char *type) {
  if (!strncmp(type, "option-", 7)) {
    if (!strcmp(s, "none")) return 1;
    type += 7;
  }
  if (!strcmp(type, "flag")) return !strcmp(s, "0") || !strcmp(s, "1");
  return !strcmp(type, "nat") && decimal(s);
}

static int matches(const char *left, const char *right, const char *type) {
  return result(left, type) && result(right, type) && !strcmp(left, right);
}

static void controls(void) {
  current = "comparison controls";
  if (matches("trap", "trap", "option-nat") || matches("none", "none", "nat") ||
      matches("2", "2", "flag") || matches("18446744073709551616", "18446744073709551616", "nat") ||
      matches("4", "5", "nat") || matches("", "", "nat") ||
      !matches("none", "none", "option-nat") || !matches("18446744073709551615", "18446744073709551615", "nat"))
    failure("a matching trap or malformed result passed");
}

/* Independent oracle. Run the checked source directly, without lowering
   or using the CLI interpreter. Keep all of its values in one arena per
   program so that no cached definition can outlive its environment. */
static Arena arena;
static Machine machine;
static Diag diag;

static int prepare(const char *file, unsigned count) {
  DeclList decls = {0};
  Entry e;
  unsigned found = 0;
  arena_init(&arena, (size_t)1 << 30);
  diag_init(&diag);
  char *src = arena_alloc(&arena, SOURCE_MAX_BYTES + 1u);
  must(src != NULL, "source buffer");
  read_file(file, src, SOURCE_MAX_BYTES + 1u);
  if (!front_load(&arena, file, src, strlen(src), &decls, &diag) ||
      !check_program(&arena, &decls, &machine, &diag)) return 0;
  for (uint32_t i = 0; i < machine.def_count; i++) {
    machine.fuel = EVAL_FUEL_STEPS;
    if (machine.defs[i].origin == ORIGIN_PROGRAM && entry_of(&machine, machine.defs[i].type, &e))
      ++found;
  }
  return !diag.set && found == count;
}

static int normal(const char *const *args, const char *type) {
  uint32_t i;
  uint64_t nums[ENTRY_PARAMS_MAX], value;
  int present;
  Entry e;
  char answer[32];
  for (i = 0; i < machine.def_count; i++)
    if (machine.defs[i].origin == ORIGIN_PROGRAM && !strcmp(args[0], machine.defs[i].name)) break;
  if (i == machine.def_count) return 0;
  machine.def = machine.defs[i].name;
  machine.fuel = EVAL_FUEL_STEPS;
  if (!entry_of(&machine, machine.defs[i].type, &e)) return 0;
  for (uint32_t j = 0; j < e.param_count; j++) {
    if (!args[j + 1u] || !decimal(args[j + 1u])) return 0;
    nums[j] = strtoull(args[j + 1u], NULL, 10);
  }
  if (args[e.param_count + 1u] || !entry_eval(&machine, i, &e, nums, &value, &present) || diag.set) {
    if (diag.set) diag_print(&diag, stderr);
    return 0;
  }
  if (present) snprintf(answer, sizeof answer, "%llu", (unsigned long long)value);
  else strcpy(answer, "none");
  ++normalizations;
  if (!matches(answer, out, type)) {
    ++mismatches;
    fprintf(stderr, "source %s versus interpreter %s\n", answer, out);
    return 0;
  }
  return 1;
}

/* A decimal or 'none', with one complete line and no diagnostic. */
static int scalar(const char *file, const char *call, const char *type) {
  const char *args[IR_MAX_ARGS + 5u] = { LANGC, "eval", file };
  char copy[MAX_LINE];
  size_t n;
  must(strlen(call) < sizeof copy, "call too long");
  strcpy(copy, call);
  split(copy, args + 3, IR_MAX_ARGS + 2u);
  if (!success(args, NULL)) return 0;
  n = strlen(out);
  if (n && out[n - 1u] == '\n') out[--n] = 0;
  else return 0;
  if (!strcmp(out, "trap")) ++traps;
  return result(out, type) && normal(args + 3, type);
}

static void vectors(const char *name, const char *base) {
  FILE *f = open_file(name, "r");
  char line[MAX_LINE], file[MAX_LINE];
  while (fgets(line, sizeof line, f)) {
    const char *args[IR_MAX_ARGS + 5u] = { LANGC, "eval", file };
    char *arrow = strstr(line, " => ");
    char *space = strchr(line, ' ');
    int n;
    must(arrow && space && space < arrow && strchr(arrow, '\n'), "invalid eval vector");
    *arrow = *space = 0;
    n = snprintf(file, sizeof file, "%s%s.lang", base, line);
    must(n > 0 && (size_t)n < sizeof file, "eval path");
    current = file;
    split(space + 1, args + 3, IR_MAX_ARGS + 2u);
    if (!success(args, NULL) || strcmp(out, arrow + 4) || !strcmp(out, "trap\n")) {
      fprintf(stderr, "eval %s expected %sactual %.250s\n", args[3], arrow + 4, out);
      failure("evaluation");
    }
    ++evaluations;
  }
  close_file(f);
}

static int instructions(char *dump);

/* This deliberately trapping negative control is never compiler output.
   A valid call must fail. An invalid batch must not execute its valid
   prefix. Both tests would fail if the host treated traps as results. */
static void host_control(void) {
  static const unsigned char bytes[] = {
    0, 0x61, 0x73, 0x6d, 1, 0, 0, 0,
    0, 25, 10, 'p','a','r','l','e','y','.','a','b','i',
    'b','o','o','m',' ','n','a','t',' ','f','l','a','g','\n',
    1, 6, 1, 0x60, 1, 0x7e, 1, 0x7e,
    3, 2, 1, 0,
    7, 8, 1, 4, 'b','o','o','m', 0, 0,
    10, 5, 1, 3, 0, 0, 11
  };
  const char *batch[] = {NODE, HOST, binary, "-", NULL};
  current = "host negative control";
  FILE *f = open_file(binary, "wb");
  must(fwrite(bytes, 1, sizeof bytes, f) == sizeof bytes, "trapping control");
  close_file(f);
  if (!OK("/opt/homebrew/bin/wasm-validate", binary)) return;
  if (!OK("/opt/homebrew/bin/wasm-objdump", "-d", binary) || instructions(out))
    failure("accepted the trapping instruction in a validated module");
  if (RUN(NODE, HOST, binary, "boom", "1") != 1 || *out || strcmp(err, "HOST_TRAP\n"))
    failure("a matching trap must fail");
  f = open_file(input, "w");
  fputs("boom 1\nboom 2\n", f);
  close_file(f);
  if (run(batch, input) != 2 || *out || strcmp(err, "HOST_ARGS\n"))
    failure("called first export before preflight finished");
  puts("negative control: trap detected, invalid batch refused before first call");
}

static void limits(void) {
  char allow[256];
  current = "maximum stack and heap";
  snprintf(allow, sizeof allow, "--allow-read=%s", binary);
  if (!OK("build/safetytool", binary)) return;
  fputs(out, stdout);
  if (!OK("/opt/homebrew/bin/wasm-validate", binary)) return;
  if (!OK(NODE, HOST, binary, "limit") || strcmp(out, "0\n")) failure("Node boundary");
  if (!OK(DENO, "run", "--no-config", "--no-lock", "--no-remote", "--cached-only",
          "--no-prompt", allow, HOST, binary, "limit") || strcmp(out, "0\n"))
    failure("Deno boundary");
  printf("boundary: %u words, %u operands, %u IR locals, both engines\n",
         IR_WORDS, IR_MAX_STACK, IR_MAX_LOCALS);
}

static void host_refusals(void) {
  static const char *const invalid[] = {
    "addPrice 1", "addPrice 1 2 3", "addPrice x 1", "addPrice -1 1",
    "addPrice 18446744073709551616 1", "addPrice 0x10 2", "pick 2 4 9",
    "pick 18446744073709551615 5 6", "square 32", "square 4294967296",
    "addPrice 000000000000000000001 0", "nope", "constructor"
  };
  const char *call[IR_MAX_ARGS + 5u];
  current = ENTRIES;
  for (size_t k = 0; k < sizeof invalid / sizeof *invalid; k++) {
    char copy[128];
    int missing = k + 2u >= sizeof invalid / sizeof *invalid;
    int status;
    strcpy(copy, invalid[k]);
    split(copy, call + 3, IR_MAX_ARGS + 2u);
    call[0] = LANGC;
    call[1] = "eval";
    call[2] = ENTRIES;
    status = run(call, NULL);
    refuse(status, missing ? 1 : 2, missing ? "EVAL_ENTRY" : "EVAL_ARGS", call[3]);
    call[0] = NODE;
    call[1] = HOST;
    call[2] = binary;
    if (run(call, NULL) != 2 || *out || strcmp(err, "HOST_ARGS\n")) failure(invalid[k]);
    ++bad_inputs;
  }
  {
    FILE *f = open_file(input, "w");
    const char *args[] = {NODE, HOST, binary, "-", NULL};
    fputs("addPrice 19 23\npick 2 5 6\n", f);
    close_file(f);
    if (run(args, input) != 2 || *out || strcmp(err, "HOST_ARGS\n")) failure("invalid batch");
    ++bad_inputs;
  }
  {
    static const char *const blank[] = {"addPrice 19 23\n\naddPrice 1 2\n", "\n"};
    const char *args[] = {NODE, HOST, binary, "-", NULL};
    for (size_t k = 0; k < sizeof blank / sizeof *blank; k++) {
      FILE *f = open_file(input, "w");
      fputs(blank[k], f);
      close_file(f);
      if (run(args, input) != 2 || *out || strcmp(err, "HOST_ARGS\n")) failure("blank batch line");
      ++bad_inputs;
    }
  }
  {
    static const unsigned char bad_utf8[] = {
      0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00,
      0x00, 0x0c, 0x0a, 'p', 'a', 'r', 'l', 'e', 'y', '.', 'a', 'b', 'i', 0xff
    };
    char bad[1024];
    path(bad, sizeof bad, dir, "bad-abi.wasm");
    const char *args[] = {NODE, HOST, bad, "f", NULL};
    FILE *f = open_file(bad, "wb");
    must(fwrite(bad_utf8, 1, sizeof bad_utf8, f) == sizeof bad_utf8, "write bad utf8 wasm");
    close_file(f);
    if (run(args, NULL) != 1 || *out || strcmp(err, "HOST_ABI\n")) failure("invalid utf8 abi");
    must(!unlink(bad), bad);
    ++bad_inputs;
  }
}

/* Exhaust small finite domains. Include every S1 point and all four
   high boundaries for unbounded operands, even in a mixed signature. */
static const char *const samples[] = {
  "0", "1", "2", "3", "5", "7", "4294967295", "4294967296", "4294967297",
  "18446744073709551614", "18446744073709551615"
};

typedef struct {
  FILE *calls, *answers;
  const char *file, *type;
  char call[MAX_LINE];
  size_t cases;
} Grid;

static void grid(Grid *g, const char *const *types, size_t used) {
  if (!*types) {
    if (!scalar(g->file, g->call, g->type)) {
      fprintf(stderr, "call %s: %.200s %.200s\n", g->call, out, err);
      failure("invalid scalar");
      return;
    }
    fprintf(g->calls, "%s\n", g->call);
    fprintf(g->answers, "%s %s\n", g->type, out);
    ++g->cases;
    return;
  }
  uint64_t bound = !strcmp(*types, "flag") ? 2 : 0;
  if (!strncmp(*types, "fin", 3)) {
    must(decimal(*types + 3), "bad Fin ABI");
    bound = strtoull(*types + 3, NULL, 10);
    must(bound > 0, "empty Fin ABI");
  } else must(bound || !strcmp(*types, "nat"), "unknown argument");
  size_t count = bound && bound <= 64 ? (size_t)bound : sizeof samples / sizeof *samples + !!bound;
  for (size_t j = 0; j < count; j++) {
    uint64_t x = bound && bound <= 64 ? j :
                 bound && j == count - 1u ? bound - 1u : strtoull(samples[j], NULL, 10);
    if (bound && x >= bound) continue;
    int n = snprintf(g->call + used, sizeof g->call - used, " %llu", (unsigned long long)x);
    must(n > 0 && (size_t)n < sizeof g->call - used, "grid call too long");
    grid(g, types + 1, used + (size_t)n);
  }
}

static void compare(const Grid *g, int deno) {
  char allow[256], row[128], call[MAX_LINE];
  const char *node_args[] = {NODE, HOST, binary, "-", NULL};
  const char *deno_args[] = {DENO, "run", "--no-config", "--no-lock", "--no-remote",
                            "--cached-only", "--no-prompt", allow, HOST, binary, "-", NULL};
  snprintf(allow, sizeof allow, "--allow-read=%s", binary);
  if (!success(deno ? deno_args : node_args, input)) {
    if (strstr(err, "HOST_TRAP")) ++traps;
    return;
  }
  FILE *answers = open_file(expected, "r"), *calls = open_file(input, "r");
  char *actual = out;
  size_t count = 0;
  while (fgets(row, sizeof row, answers)) {
    char *space = strchr(row, ' '), *end = strchr(actual, '\n');
    must(space && fgets(call, sizeof call, calls), "lost differential call");
    *space = 0;
    space[1 + strcspn(space + 1, "\n")] = 0;
    if (end) *end = 0;
    if (!end || !matches(space + 1, actual, row)) {
      if (!strcmp(actual, "trap")) ++traps;
      ++mismatches;
      fprintf(stderr, "%s %s wanted %s got %.120s\n", deno ? "deno" : "node", call, space + 1, actual);
      failure("differential");
      if (!end) break;
    }
    actual = end + 1;
    ++count;
  }
  if (count != g->cases || *actual || fgetc(calls) != EOF) failure("result count");
  comparisons += (unsigned)count;
  close_file(answers);
  close_file(calls);
}

static unsigned lines_with(const char *s, const char *start) {
  unsigned n = 0;
  while (s && *s) {
    if (!strncmp(s, start, strlen(start))) ++n;
    s = strchr(s, '\n');
    if (s) ++s;
  }
  return n;
}

/* WABT also prints local groups and empty continuation rows for long
   immediates. Accept only the instruction set used by the writer. */
static int known_instruction(const char *op) {
  static const char *const names[] = {
    "block", "loop", "if", "else", "end", "br", "br_if", "br_table",
    "return", "select", "local.get", "local.set", "local.tee", "global.get",
    "global.set", "i64.load", "i64.store", "i32.const", "i64.const", "i64.eqz",
    "i64.eq", "i64.lt_u", "i64.gt_u", "i64.le_u", "i64.ge_u", "i64.add",
    "i64.sub", "i64.mul", "i64.div_u", "i64.rem_u", "i64.or", "i32.wrap_i64",
    "i64.extend_i32_u"
  };
  for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
    if (!strcmp(names[i], op)) return 1;
  return 0;
}

/* Count decoded instructions independently of the compiler's reader. */
static int instructions(char *dump) {
  char op[64], prior[64] = "";
  for (char *p = dump; (p = strchr(p, '|')); ) {
    ++p;
    p += strspn(p, " \t");
    if (*p == '\n' || !strncmp(p, "local[", 6)) continue;
    if (sscanf(p, "%63s", op) != 1 || !known_instruction(op)) return 0;
    if (!strcmp(op, "br_table")) ++tables;
    if (!strcmp(op, "loop")) ++loops;
    if (!strcmp(op, "i64.load") || !strcmp(op, "i64.store")) ++accesses;
    if (!strcmp(op, "i64.div_u") || !strcmp(op, "i64.rem_u")) {
      if (strcmp(prior, "select")) return 0;
      ++divides;
    }
    strcpy(prior, op);
  }
  return 1;
}

static void disassembly_controls(void) {
  static const char *const bad[] = {
    "unreachable", "call_indirect 0", "memory.grow 0", "call 0",
    "i64.div_u", "i64.rem_u", "i64.div_s", "i32.rem_s", "i32.trunc_f64_u"
  };
  current = "disassembly controls";
  for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
    char row[128];
    snprintf(row, sizeof row, "| local.get 0\n| %s\n| end\n", bad[i]);
    if (instructions(row)) failure(bad[i]);
  }
}

static void module(const char *file) {
  char abi[65536], header[64];
  Grid g = {0};
  current = file;
  if (!OK(LANGC, "check", file) || strcmp(out, "ok\n")) {
    failure("expected ok");
    return;
  }
  if (!OK(LANGC, "abi", file)) return;
  must(strlen(out) < sizeof abi, "long ABI");
  strcpy(abi, out);
  unsigned n = lines_with(abi, "");
  if (!OK(LANGC, "ir", file)) return;
  if (lines_with(out, "func ") != n) failure("IR entry count");
  if (!OK(LANGC, "build", file, "-o", binary) ||
      !OK("/opt/homebrew/bin/wasm-validate", binary) ||
      !OK("/opt/homebrew/bin/wasm-objdump", "-x", "-d", binary)) return;
  snprintf(header, sizeof header, "Export[%u]:", n);
  if (!strstr(out, header) || !strstr(out, "memory[0] pages: initial=1 max=1\n") ||
      !strstr(out, "Memory[1]:") || !strstr(out, "parley.abi") ||
      strstr(out, "Import[") || strstr(out, "Table[") || strstr(out, "Start:") ||
      !instructions(out)) failure("unsafe module");
  if (!strcmp(file, ENTRIES)) host_refusals();
  if (!prepare(file, n)) {
    failure("source oracle");
    arena_release(&arena);
    return;
  }
  g.file = file;
  g.calls = open_file(input, "w");
  g.answers = open_file(expected, "w");
  for (char *line = abi; *line;) {
    char *end = strchr(line, '\n');
    const char *parts[IR_MAX_ARGS + 3];
    must(end != NULL, "truncated ABI");
    *end = 0;
    must(split(line, parts, IR_MAX_ARGS + 3) >= 2, "invalid ABI");
    must(strlen(parts[0]) < sizeof g.call, "long name");
    strcpy(g.call, parts[0]);
    g.type = parts[1];
    grid(&g, parts + 2, strlen(g.call));
    line = end + 1;
  }
  close_file(g.calls);
  close_file(g.answers);
  arena_release(&arena);
  compare(&g, 0);
  compare(&g, 1);
  printf("module %s entries %u inputs %zu\n", file, n, g.cases);
  ++modules;
}

static int compare_names(const void *a, const void *b) { return strcmp(a, b); }

static size_t files(const char *base, char names[][256]) {
  DIR *dirp = opendir(base);
  struct dirent *e;
  size_t n = 0;
  must(dirp != NULL, base);
  while ((e = readdir(dirp))) {
    size_t len = strlen(e->d_name);
    if (len < 6 || strcmp(e->d_name + len - 5, ".lang")) continue;
    must(n < MAX_FILES && len < 256, "fixture list");
    strcpy(names[n++], e->d_name);
  }
  must(!closedir(dirp) && n, "empty fixture list");
  qsort(names, n, sizeof *names, compare_names);
  return n;
}

static void suites(void) {
  char names[MAX_FILES][256], file[512], name[256], code[64];
  size_t count = files("examples", names);
  for (size_t i = 0; i < count; i++) {
    path(file, sizeof file, "examples", names[i]);
    module(file);
    ++examples;
  }
  const char *dirs[] = {"test/parse", "test/check", "test/s2", "test/s4", "test/s5"};
  for (size_t k = 0; k < sizeof dirs / sizeof *dirs; k++) {
    unsigned char covered[MAX_FILES] = {0};
    int got, deep_covered = 0;
    size_t n = files(dirs[k], names);
    unsigned before = rejected;
    path(file, sizeof file, dirs[k], "expect.txt");
    FILE *f = open_file(file, "r");
    while ((got = fscanf(f, "%255s %63s", name, code)) == 2) {
      if (k == 0 && !strcmp(name, "deep.lang")) {
        must(!deep_covered, "duplicate fixture");
        deep_covered = 1;
        FILE *tmp = open_file(source, "w");
        fputs("def deep : Nat := ", tmp);
        for (int j = 0; j < 1100; j++) fputc('(', tmp);
        fputc('1', tmp);
        for (int j = 0; j < 1100; j++) fputc(')', tmp);
        fputc('\n', tmp);
        close_file(tmp);
        negative(source, code);
        continue;
      }
      path(file, sizeof file, dirs[k], name);
      size_t j = 0;
      while (j < n && strcmp(names[j], name)) j++;
      must(j < n && !covered[j], "missing or duplicate fixture");
      covered[j] = 1;
      if (k == 4 && !strcmp(code, "ok")) {
        current = file;
        if (!OK(LANGC, "check", file) || strcmp(out, "ok\n")) failure("Task admission");
        const char *abi = !strcmp(name, "paths.lang") ? "projected nat\n" : "";
        if (!OK(LANGC, "abi", file) || strcmp(out, abi)) failure("unexpected Task ABI");
        if (*abi) {
          module(file);
          ++focused;
        } else {
          if (!access(binary, F_OK)) must(!unlink(binary), binary);
          refuse(RUN(LANGC, "build", file, "-o", binary), 1, "REFUSE_RESIDUAL", NULL);
          if (!access(binary, F_OK)) failure("module for Task or Entry");
        }
      } else if (!strcmp(code, "ok")) {
        must(k == 2 || k == 3, "unexpected positive case");
        module(file);
        ++focused;
      } else negative(file, code);
    }
    must(got == EOF && feof(f) && !ferror(f), "bad expectation row");
    close_file(f);
    if (k == 0 && !deep_covered) {
      current = "deep.lang";
      failure("missing test expectation");
    }
    for (size_t j = 0; j < n; j++) if (!covered[j]) {
      current = names[j];
      failure("missing test expectation");
    }
    printf("%s refusals: %u\n", dirs[k], rejected - before);
  }
  negative("test/ir/tree.lang", "REFUSE_RUNTIME_TREE");
  negative("test/ir/closure.lang", "REFUSE_RUNTIME_CLOSURE");
  module("test/ir/spine.lang");
  module("test/ir/lazy.lang");
  module("test/ir/proof-trap.lang");
}

static void save(const char *text) {
  FILE *f = open_file(source, "w");
  fputs(text, f);
  close_file(f);
}

static void roundtrip(const char *prelude, const char *type, const char *term,
                      const char *call, const char *answer) {
  FILE *f = open_file(source, "w");
  fprintf(f, "%sdef value : %s := %s\n", prelude, type, term);
  close_file(f);
  if (!OK(LANGC, "eval", source, "value")) return;
  f = open_file(source, "w");
  fprintf(f, "def value : %s := %s\ndef answer : Nat := %s\n", type, out, call);
  close_file(f);
  if (!OK(LANGC, "eval", source, "answer") || strcmp(out, answer)) failure(call);
}

/* Make real byte boundaries without committing very large or invalid files. */
static void padded(const char *head, int byte, size_t n, const char *tail) {
  FILE *f = open_file(source, "wb");
  fputs(head, f);
  for (size_t i = 0; i < n; ++i) fputc(byte, f);
  fputs(tail, f);
  close_file(f);
}

/* Invalid bytes cannot appear in a checked Text. Exercise the raw
   decoder boundary too, including lengths that must not be read. */
static void decode_error(const Value *target, const char *p, size_t len, const char *want) {
  const Value *r = decode_cell(&machine, target, (TextSpan){p, len});
  if (diag.set || !val_is(r, OP_CTOR) || r->inst >= machine.ctor_count ||
      strcmp(machine.ctors[r->inst].name, "Err") || r->argc != 3 ||
      r->args[0] != target || !val_is(r->args[2], OP_CTOR) ||
      r->args[2]->inst >= machine.ctor_count ||
      strcmp(machine.ctors[r->args[2]->inst].name, want))
    failure(want);
}

/* Only the signature changes between each pair of cases. [] reaches
   the decoder as a shape error at the limit, never above it. */
static void codec_limit(FILE *f, unsigned over) {
  fputs("def fromWire := decode Target \"[]\"\n", f);
  close_file(f);
  if (over) refuse(RUN(LANGC, "check", source), 1, "REFUSE_CODEC", "fromWire");
  else if (!OK(LANGC, "eval", source, "fromWire") ||
           strcmp(out, "Err Target DecodeFault WrongShape\n")) failure("codec signature boundary");
}

static void codec_boundaries(void) {
  for (unsigned over = 0; over <= 1; ++over) {
    current = "fields per constructor";
    FILE *f = open_file(source, "w");
    fputs("cell Target := packFields", f);
    for (unsigned i = 0; i < 32 + over; ++i) fprintf(f, " (f%u : Nat)", i);
    fputc('\n', f);
    codec_limit(f, over);
    current = "nested cell depth";
    f = open_file(source, "w");
    fputs("cell Layer0 := leaf0\n", f);
    for (unsigned i = 1; i < 15 + over; ++i)
      fprintf(f, "cell Layer%u := wrap%u (child%u : Layer%u)\n", i, i, i, i - 1);
    fprintf(f, "cell Target := wrapAll (root : Layer%u)\n", 14 + over);
    codec_limit(f, over);
    current = "expanded codec work";
    f = open_file(source, "w");
    fputs("cell Row0 := base0\n", f);
    /* W(0) = 1, W(i+1) = 3 + 2*W(i). W(6) = 253. */
    for (unsigned i = 1; i <= 6; ++i)
      fprintf(f, "cell Row%u := row%u (l%u : Row%u) (r%u : Row%u)\n", i, i, i, i-1, i, i-1);
    fprintf(f, "cell Target := rowAll (root : Row6) (other : Nat)%s\n",
            over ? " (extra : Unit)" : "");
    codec_limit(f, over);
  }
}

static void data_boundaries(void) {
  static const char *const broken[] = {
    "\x80", "\xc0\x80", "\xc1\xbf", "\xc2", "\xe0\x80\x80", "\xed\xa0\x80",
    "\xe2\x82", "\xe2\x7f\xa1", "\xf0\x80\x80\x80", "\xf4\x90\x80\x80",
    "\xf5\x80\x80\x80", "\xf0\x9f\x9a", "\xff"
  };
  current = "S4 byte boundaries";
  must(prepare("test/s4/text.lang", 1), "prepare checked decoder");
  const Value *target = data_type(&machine, "Ordering");
  must(codec_accepts(&machine, target), "checked Ordering codec");
  decode_error(target, NULL, SIZE_MAX, "TooLarge");
  decode_error(target, NULL, 5, "InvalidText");
  decode_error(target, NULL, 0, "InvalidSyntax");
  decode_error(target, "[0]\0", 4, "InvalidSyntax");
  for (size_t i = 0; i < sizeof broken / sizeof *broken; ++i) {
    decode_error(target, broken[i], strlen(broken[i]), "InvalidText");
    FILE *f = open_file(source, "wb");
    fprintf(f, "def bad := \"%s\"\n", broken[i]);
    close_file(f);
    refuse(RUN(LANGC, "check", source), 1, "LEX_UTF8", NULL);
  }
  for (unsigned i = 0; i < 2; ++i) {
    const char *want = i ? "TooLarge" : "WrongShape";
    char buf[1100];
    size_t depth = 31 + i;
    memset(buf, '[', depth);
    buf[depth] = '0';
    memset(buf + depth + 1, ']', depth);
    decode_error(target, buf, depth * 2 + 1, want);
    size_t n = 511 + i;
    for (size_t j = 0; j < n; ++j) {
      buf[2*j] = j ? ',' : '[';
      buf[2*j+1] = '0';
    }
    buf[2*n] = ']';
    decode_error(target, buf, 2*n + 1, want);
  }
  /* Exact depth 32 and 512 nodes must still report syntax errors before TooLarge. */
  {
    char buf[1100];
    memset(buf, '[', 32);
    decode_error(target, buf, 32, "InvalidSyntax");
    for (size_t j = 0; j < 511; ++j) {
      buf[2*j] = j ? ',' : '[';
      buf[2*j+1] = '0';
    }
    buf[1022] = ',';
    buf[1023] = ']';
    decode_error(target, buf, 1024, "InvalidSyntax");
  }
  arena_release(&arena);
  save("def bad := \"unclosed");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  save("def bad := \"a\nb\"");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  save("def bad := \"\\ud800\\u12\"");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  save("def bad := \"\\ud800\\u12\"\n");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  save("def bad := \"\\ud800");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  save("def bad := \"\\udc00");
  refuse(RUN(LANGC, "check", source), 1, "LEX_TEXT", NULL);
  roundtrip("", "Text", "\"\\u0000\\u007f\\u0080\\u07ff\\u0800\\ud7ff\\ue000\\uffff"
            "\\ud800\\udc00\\udbff\\udfff\"", "byteCount (length value)", "26\n");
  padded("def s := \"", 'a', 65536, "\"\ndef size : Nat := byteCount (length s)\n");
  if (!OK(LANGC, "eval", source, "size") || strcmp(out, "65536\n")) failure("exact literal cap");
  if (!OK(LANGC, "eval", source, "s") || out[0] != '"' || strspn(out + 1, "a") != 65536 ||
      strcmp(out + 65537, "\"\n")) failure("print the entire maximum literal");
  padded("def controls := \"", 127, 65536,
         "\"\ndef fullSnapshot := Snapshot controls\n"
         "def fullReply := reply controls (counts none none none none none)\n");
  const char *const outputs[] = {"controls", "fullSnapshot", "fullReply"};
  const char *const prefixes[] = {"\"", "Snapshot \"", "reply \""};
  const char *const suffixes[] = {"\"\n", "\"\n", "\" (counts none none none none none)\n"};
  for (unsigned i = 0; i < 3; ++i) {
    if (!OK(LANGC, "eval", source, outputs[i])) continue;
    size_t plen = strlen(prefixes[i]);
    if (strncmp(out, prefixes[i], plen)) {
      failure("maximum escaped text");
      continue;
    }
    const char *p = out + plen;
    unsigned n = 0;
    while (n < 65536 && !strncmp(p, "\\u007f", 6)) { ++n; p += 6; }
    if (n != 65536 || strcmp(p, suffixes[i]))
      failure("maximum escaped text");
  }
  padded("def bad := \"", 'a', 65535, "\xc3\xa9\"\n");
  refuse(RUN(LANGC, "check", source), 1, "TEXT_BOUND", NULL);
  padded("def half := \"", 'b', 32768, "\"\ndef full := append half half\n"
         "def size : Nat := byteCount (length full)\n");
  if (!OK(LANGC, "eval", source, "size") || strcmp(out, "65536\n")) failure("exact append cap");
  FILE *f = open_file(source, "a");
  fputs("def bad := append full \"x\"\n", f);
  close_file(f);
  refuse(RUN(LANGC, "check", source), 1, "TEXT_BOUND", "bad");
  for (size_t i = 0; i < 2u; ++i) {
    padded("cell Choice := yes | no\ndef data := decode Choice \"[0]", ' ', 8189u + i, "\"\n");
    const char *expected_value = i ? "Err Choice DecodeFault TooLarge\n" : "Ok Choice DecodeFault yes\n";
    if (!OK(LANGC, "eval", source, "data") || strcmp(out, expected_value)) failure("decode byte cap");
    padded("def a := Pi \"", 'p', 128 + i, "\" ReadOnly\n");
    if (i) refuse(RUN(LANGC, "check", source), 1, "AGENT_MODEL", "a");
    else if (!OK(LANGC, "check", source)) failure("exact model cap");
  }
  /* Pin the entire ABI for each file, including absence of data exports. */
  static const struct { const char *file, *abi; } exports[] = {
    {"test/s4/text.lang", "observedBytes nat\n"},
    {"test/s4/limits.lang", "perTurn nat\n"},
    {"test/s4/reply.lang", "asNumber nat\n"},
    {"test/s4/decode.lang", "successCode nat\n"},
    {"test/s4/result.lang", "answer nat\n"},
    {"test/s4/agent.lang", "primary nat\n"},
    {"test/s4/fault.lang", "lastFault nat\n"},
    {"test/s4/event.lang", "unknownPhaseCode nat\n"}
  };
  for (size_t i = 0; i < sizeof exports / sizeof *exports; ++i)
    if (!OK(LANGC, "abi", exports[i].file) || strcmp(out, exports[i].abi))
      failure(exports[i].file);
  refuse(RUN(LANGC, "eval", "test/s4/text.lang", "joined", "1"), 2, "EVAL_ARGS", "joined");
  printf("S4 byte, decoder, model and ABI boundary checks finished\n");
}

static void review(void) {
  char want[4096];
  size_t used = 0;
  current = "roundtrip";
  roundtrip("def keep : Nat -> Nat -> Nat := fun x y => x\n",
            "Unit -> Nat -> Nat -> Nat", "fun u y => keep y", "value unit 4 9", "4\n");
  roundtrip("def constant : Unit -> Color := fun u => red\n",
            "Unit -> Color", "fun red => constant red", "fold 1 2 3 (value unit)", "1\n");
  roundtrip("", "Unit -> (x y : Nat) -> AddFits x y -> Nat",
            "fun u => natAdd", "value unit 4 9 fits", "13\n");
  current = "70 live binders";
  FILE *f = open_file(source, "w");
  fputs("def value : ", f);
  for (int i = 0; i < 70; i++) fputs("Unit -> ", f);
  fputs("Unit := fun ", f);
  for (int i = 0; i < 70; i++) {
    fprintf(f, "u%d ", i);
    used += (size_t)snprintf(want + used, sizeof want - used, "fun u%d => ", i);
  }
  fputs("=> u69\n", f);
  close_file(f);
  strcat(want, "u69\n");
  if (!OK(LANGC, "eval", source, "value") || strcmp(out, want)) failure("binder names");
  current = "Sum bind";
  save("def input : Sum Nat Nat := inl 7\n"
       "def output : Sum Nat Flag := bind input (fun x => inr flagYes)\n"
       "def right : Sum Nat Nat := inr 7\n"
       "def mapped : Sum Nat Flag := bind right (fun x => inr flagYes)\n");
  if (!OK(LANGC, "eval", source, "output") || strcmp(out, "inl 7\n")) failure("error");
  if (!OK(LANGC, "eval", source, "mapped") || strcmp(out, "inr flagYes\n")) failure("success");
  current = "truncated normal form";
  save("def value : List Nat := fold (fun xs => cons 0 xs) nil 10000\n");
  refuse(RUN(LANGC, "eval", source, "value"), 1, "EVAL_PRINT", "value");
  current = "65 diagnostic binders";
  f = open_file(source, "w");
  fputs("def capture : (", f);
  for (int i = 0; i < 65; i++) fprintf(f, "a%d ", i);
  fputs(": Nat) -> Path (Nat -> Nat) (fun (y : Nat) => a64) (fun (y : Nat) => 0) := fun (", f);
  for (int i = 0; i < 65; i++) fprintf(f, "a%d ", i);
  fputs(": Nat) => refl\n", f);
  close_file(f);
  refuse(RUN(LANGC, "check", source), 1, "PATH_END", "capture");
  if (!strstr(err, "fun y => a64")) failure("binder capture in diagnostic");
  current = "usage";
  if (RUN(LANGC) != 2 || RUN(LANGC, "check", "build/nonexistent.lang") != 2) failure("usage status");
  if (RUN(LANGC, "build", ENTRIES, "-o", "build/nonexistent_dir/out.wasm") != 2 || !strstr(err, "IO:"))
    failure("build io status");
}

static void task_vectors(void) {
  const char *file = "test/s5/turns.lang";
  static const struct { const char *name, *world, *want; } tests[] = {
    {"x", "stream", "Ok Reply Fault (reply \"final\" (counts none none none none none))"},
    {"request", "stream", "Ok Reply Fault (reply \"final\" (counts none none none none none))"},
    {"finalOnly", "stream", "\"final\""},
    {"one", "stream", "Err Reply Fault Over"},
    {"x", "cap", "Err Reply Fault Over"},
    {"x", "timeout", "Err Reply Fault TimedOut"},
    {"race", "tie", "Err Reply Fault Denied"},
    {"backwards", "tie", "Err Reply Fault Denied"},
    {"leftRace", "tie", "Err Reply Fault Denied"},
    {"rightRace", "tie", "Err Reply Fault Denied"},
    {"reorderedRace", "tie", "Err Reply Fault Denied"},
    {"atEnd", "tie", "Err Reply Fault Denied"},
    {"repeated", "duplicate", "Err Reply Fault Refused"},
    {"duplicate", "duplicate", "pair (Err Reply Fault Denied) (Err Reply Fault Refused)"},
    {"fromReply", "retry", "Ok Reply Fault (reply \"other\" (counts (some 0) (some 7) none none none))"},
    {"sequentialLeft", "replies", "Err Reply Fault (Broken Transport)"},
    {"sequentialRight", "replies", "Err Reply Fault (Broken Transport)"},
    {"pureLeft", "empty", "Limited"},
    {"pureRight", "empty", "Limited"},
  };
  for (size_t i = 0; i < sizeof tests / sizeof *tests; ++i) {
    char world[128], want[512];
    current = tests[i].name;
    snprintf(world, sizeof world, "test/s5/%s.world", tests[i].world);
    snprintf(want, sizeof want, "%s\n", tests[i].want);
    if (!OK(LANGC, "mock", file, current, world) || strcmp(out, want)) {
      fprintf(stderr, "%s expected %s, got %.500s\n", current, tests[i].want, out);
      failure("mock output");
    }
  }
  const char *entry = "test/s5/entry.lang";
  current = "mock input envelope";
  if (!OK(LANGC, "mock", entry, "start", "test/s5/entry.world") ||
      strcmp(out, "exit \"yes\" Success\n")) failure("mock entry");
  if (!OK(LANGC, "mock", entry, "echo", "test/s5/empty.world", "🚲", "a") ||
      strcmp(out, "exit \"🚲\" Success\n")) failure("mock input");
  if (!OK(LANGC, "mock", entry, "emptyCostsMore", "test/s5/entry.world") ||
      strcmp(out, "exit \"yes\" Success\n")) failure("empty input branch");
  if (!OK(LANGC, "mock", entry, "emptyCostsMore", "test/s5/empty.world", "") ||
      strcmp(out, "exit \"skip\" Success\n")) failure("nonempty input branch");
  if (!OK(LANGC, "mock", entry, "each", "test/s5/two-inputs.world", "go", "go") ||
      strcmp(out, "exit \"complete\" Success\n")) failure("bounded prompt fold");
  if (!OK(LANGC, "mock", entry, "start", "test/s5/rejected.world") ||
      strcmp(out, "exit \"failed\" HandledFailure\n")) failure("handled failure status");
  refuse(RUN(LANGC, "mock", entry, "echo", "test/s5/empty.world", "\x80"), 1, "INPUT_LIMIT", "echo");
  refuse(RUN(LANGC, "mock", entry, "start", "test/s5/empty.world", "12345"), 1, "INPUT_LIMIT", "start");
  refuse(RUN(LANGC, "mock", entry, "echo", "test/s5/empty.world", "", "", ""), 1, "INPUT_LIMIT", "echo");
  refuse(RUN(LANGC, "mock", file, "x", "test/s5/empty.world"), 1, "MOCK_WORLD", "x");
  refuse(RUN(LANGC, "mock", file, "x", "test/s5/tie.world", "extra"), 1, "INPUT_LIMIT", "x");
  refuse(RUN(LANGC, "eval", file, "x"), 1, "TASK_COHERENCE", "x");
  refuse(RUN(LANGC, "eval", file, "sameOutcome"), 1, "TASK_COHERENCE", "sameOutcome");
  refuse(RUN(LANGC, "eval", file, "hiddenPair"), 1, "TASK_COHERENCE", "hiddenPair");
  static const struct { const char *file, *name; unsigned prompts, ms; } limits[] = {
    {"turns", "emptyTurn", 0, 20002}, {"turns", "x", 1, 20021}, {"turns", "watched", 1, 20021},
    {"turns", "wrapped", 1, 20021},
    {"turns", "unitLeft", 1, 20021}, {"turns", "unitRight", 1, 20021},
    {"turns", "bothUnitLeft", 1, 20021}, {"turns", "bothUnitRight", 1, 20021},
    {"turns", "sequentialLeft", 3, 20059}, {"turns", "sequentialRight", 3, 20059},
    {"turns", "leftRace", 3, 20059}, {"turns", "rightRace", 3, 20059},
    {"turns", "reorderedRace", 3, 20059}, {"turns", "joined", 3, 20059},
    {"turns", "regrouped", 3, 20059}, {"turns", "repeated", 2, 20040},
    {"turns", "duplicate", 2, 20040}, {"turns", "reverseTwo", 2, 20040},
    {"bounds", "opt", 2, 20049}, {"bounds", "nestedTurn", 3, 20068},
    {"bounds", "raceEmpty", 0, 20002}, {"bounds", "isolated", 1, 20021},
    {"entry", "emptyCostsMore", 1, 20031},
    {"bounds", "sixtyFour", 64, 21218}, {"bounds", "viaFold", 2, 20040},
    {"entry", "start", 1, 20031}, {"entry", "echo", 0, 20012}, {"entry", "each", 2, 20050}
  };
  for (size_t i = 0; i < sizeof limits / sizeof *limits; ++i) {
    char prog[128], want[96];
    current = limits[i].name;
    snprintf(prog, sizeof prog, "test/s5/%s.lang", limits[i].file);
    snprintf(want, sizeof want, "P=%u W=%ums\n", limits[i].prompts, limits[i].ms);
    if (!OK(LANGC, "bounds", prog, current) || strcmp(out, want)) failure("static Task bounds");
  }
  printf("S5 CLI: %zu mock vectors, %zu bounds, 5 host refusals, 3 observer refusals\n",
         6u + sizeof tests / sizeof *tests, sizeof limits / sizeof *limits);
}

static void dialog_vectors(void) {
  const char *file = "test/s8/observations.lang";
  current = file;
  if (!OK(LANGC, "eval", file, "peek") || strcmp(out, "prompt \"next\"\n"))
    failure("a finite prompt observation");
  if (!OK(LANGC, "eval", file, "stopped") || strcmp(out, "none\n"))
    failure("a stopped observation");
  const char *names[] = {"machine", "exposed", "stored", "kept"};
  for (size_t i = 0; i < sizeof names / sizeof *names; ++i)
    refuse(RUN(LANGC, "eval", file, names[i]), 1, "TASK_COHERENCE", names[i]);
  puts("S8 CLI: 2 observations, 4 observer refusals");
}

static void style(const char *base) {
  DIR *d = opendir(base);
  struct dirent *e;
  char file[1024];
  must(d != NULL, base);
  while ((e = readdir(d))) {
    if (e->d_name[0] == '.' || !strcmp(e->d_name, "build") || !strcmp(e->d_name, "scratch")) continue;
    path(file, sizeof file, base, e->d_name);
    struct stat st;
    must(!lstat(file, &st), file);
    if (S_ISDIR(st.st_mode)) style(file);
    if (!S_ISREG(st.st_mode) || !strcmp(file, "./design/DESIGN.md") || strstr(file, ".zip")) continue;
    FILE *f = open_file(file, "rb");
    int a = 0, b = 0, byte;
    while ((byte = fgetc(f)) != EOF) {
      if (a == 0xe2 && b == 0x80 && (byte == 0x93 || byte == 0x94)) {
        current = file;
        failure("prohibited punctuation");
        break;
      }
      a = b;
      b = byte;
    }
    close_file(f);
  }
  must(!closedir(d), base);
}

int main(void) {
  current = "gate";
  must(mkdtemp(dir) != NULL, "gate directory");
  path(output, sizeof output, dir, "out");
  path(errors, sizeof errors, dir, "err");
  path(binary, sizeof binary, dir, "module.wasm");
  path(source, sizeof source, dir, "review.lang");
  path(input, sizeof input, dir, "calls");
  path(expected, sizeof expected, dir, "answers");
  controls();
  disassembly_controls();
  host_control();
  if (failures) return 1;
  limits();
  suites();
  vectors("test/eval/expect.txt", "examples/");
  vectors("test/ir/expect.txt", "");
  vectors("test/s4/eval.txt", "test/s4/");
  data_boundaries();
  codec_boundaries();
  task_vectors();
  dialog_vectors();
  review();
  style(".");
  current = "gate";
  if (!tables || !loops || !divides || !accesses || !comparisons || !bad_inputs)
    failure("missing Wasm or host coverage");
  if (mismatches || traps || comparisons != normalizations * 2u) failure("runtime error");
  printf("source and interpreter comparisons: %u\n", normalizations);
  printf("examples: %u, focused positives: %u, refusals: %u, evals: %u, host refusals: %u\n",
         examples, focused, rejected, evaluations, bad_inputs);
  printf("wasm: %u modules, %u br_table, %u loops, %u guarded divisions/remainders, %u accesses\n",
         modules, tables, loops, divides, accesses);
  printf("differential: %u inputs x Node and Deno, %u comparisons, %u mismatches, %u traps\n",
         comparisons / 2u, comparisons, mismatches, traps);
  printf("gate: %u failures\n", failures);
  if (failures) return 1;
  const char *artifacts[] = {output, errors, binary, source, input, expected};
  for (size_t i = 0; i < sizeof artifacts / sizeof *artifacts; i++)
    must(!unlink(artifacts[i]), artifacts[i]);
  must(!rmdir(dir), dir);
  return 0;
}
