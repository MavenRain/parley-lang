/* The parley-lang command line.
   Exit 0: ok. Exit 1: the program is refused. Exit 2: usage or IO. */
#include <signal.h>
#include <stdio.h>
#include <string.h>

#include "front/check.h"
#include "db/db.h"
#include "front/front.h"
#include "front/lower.h"
#include "front/mock.h"
#include "front/task.h"
#include "flow.h"
#include "mcp.h"
#include "target.h"

#define ARENA_LIMIT_BYTES ((size_t)1 << 30)

typedef enum {
  CMD_CHECK,
  CMD_BOUNDS,
  CMD_MOCK,
  CMD_EVAL,
  CMD_IR,
  CMD_ABI,
  CMD_SCAN,
  CMD_BUILD
} Command;

typedef struct {
  Command command;
  const char *prog_path;
  const char *entry;
  const char *world;
  char **args;
  int arg_count;
  const char *out_path;
  int runtime;
  int bytes;
} Options;

static const struct {
  const char *word;
  Command command;
} COMMANDS[] = {
  {"check", CMD_CHECK},
  {"bounds", CMD_BOUNDS},
  {"mock", CMD_MOCK},
  {"eval", CMD_EVAL},
  {"ir", CMD_IR},
  {"abi", CMD_ABI},
  {"scan", CMD_SCAN},
  {"build", CMD_BUILD},
};

static int usage(FILE *err) {
  fputs("usage: langc check PROG\n"
        "       langc bounds PROG NAME\n"
        "       langc mock PROG NAME WORLD [ARGS...]\n"
        "       langc eval PROG NAME [ARGS...]\n"
        "       langc ir PROG\n"
        "       langc abi PROG\n"
        "       langc build PROG [--entry NAME] -o NAME.mjs\n"
        "       langc scan PROG NAME NAME.mjs [--bytes]\n"
        "       langc build PROG -o OUT [--runtime]\n"
        "       langc [--db PATH] add FILE | rename OLD NEW\n"
        "       langc [--db PATH] type NAME | find SIGNATURE\n"
        "       langc [--db PATH] refs NAME | callers NAME | dependents NAME\n"
        "       langc [--db PATH] export SNAPSHOT | import SNAPSHOT\n"
        "       langc [--db PATH] mcp\n"
        "       langc why CODE\n", err);
  return 2;
}

static int find_command(const char *word, Command *out) {
  for (size_t i = 0; i < sizeof COMMANDS / sizeof COMMANDS[0]; i++) {
    if (strcmp(COMMANDS[i].word, word) == 0) {
      *out = COMMANDS[i].command;
      return 1;
    }
  }
  return 0;
}

static int parse_build_options(int argc, char **argv, Options *opt, Diag *diag) {
  for (int i = 3; i < argc; i++) {
    if (!strcmp(argv[i], "--entry") && i+1 < argc && !opt->entry) {
      opt->entry = argv[++i];
      continue;
    }
    int is_out = strcmp(argv[i], "-o") == 0 && i + 1 < argc;
    int is_runtime = strcmp(argv[i], "--runtime") == 0;
    if (!is_out && !is_runtime) return diag_fail(diag, "USAGE", NULL, "unknown build argument '%s'", argv[i]);
    if (is_out && opt->out_path) return diag_fail(diag, "USAGE", NULL, "duplicate output path");
    opt->out_path = is_out ? argv[i + 1] : opt->out_path;
    opt->runtime |= is_runtime;
    i += is_out;
  }
  return opt->out_path != NULL ? 1 : diag_fail(diag, "USAGE", NULL, "build needs -o OUT");
}

static int parse_options(int argc, char **argv, Options *opt, Diag *diag) {
  memset(opt, 0, sizeof *opt);
  if (argc < 3 || !find_command(argv[1], &opt->command)) {
    return diag_fail(diag, "USAGE", NULL, "expected a command and a program path");
  }
  opt->prog_path = argv[2];
  switch (opt->command) {
    case CMD_CHECK:
    case CMD_IR:
    case CMD_ABI:
      return argc == 3 ? 1 : diag_fail(diag, "USAGE", NULL, "too many arguments");
    case CMD_BOUNDS:
      if (argc != 4) return diag_fail(diag, "USAGE", NULL, "bounds needs a definition name");
      opt->entry = argv[3];
      return 1;
    case CMD_MOCK:
      if (argc < 5) return diag_fail(diag, "USAGE", NULL, "mock needs a definition name and schedule");
      opt->entry = argv[3];
      opt->world = argv[4];
      opt->args = argv + 5;
      opt->arg_count = argc - 5;
      return 1;
    case CMD_EVAL:
      if (argc < 4) return diag_fail(diag, "USAGE", NULL, "eval needs a definition name");
      opt->entry = argv[3];
      opt->args = argv + 4;
      opt->arg_count = argc - 4;
      return 1;
    case CMD_SCAN:
      if (argc != 5 && (argc != 6 || strcmp(argv[5], "--bytes")))
        return diag_fail(diag, "USAGE", NULL, "scan needs an entry and an executable");
      opt->entry = argv[3];
      opt->out_path = argv[4];
      opt->bytes = argc == 6;
      return 1;
    case CMD_BUILD:
      return parse_build_options(argc, argv, opt, diag);
  }
  return 0;
}

static int flush_stdout(Diag *diag) {
  if (fflush(stdout) == 0 && !ferror(stdout)) return 0;
  return diag_fail(diag, "IO", NULL, "cannot write output") + 2;
}

static int run_mock(const Options *opt, Machine *m, uint32_t index, const TaskBudget *b) {
  if (!b->wall_ms) return diag_fail(m->diag, "TASK_BOUND", opt->entry, "expected a bounded Task or Entry") + 1;
  char *world;
  size_t len;
  if (!read_source(m->arena, opt->world, &world, &len, m->diag)) return 2;
  MockReport report;
  if (!mock_run(m, index, b, world, len, opt->arg_count, opt->args, &report)) return 1;
  size_t cap = (size_t)16u << 20;
  char *buf = arena_alloc(m->arena, cap);
  if (!buf || !value_print_output(m, report.result, buf, cap))
    return diag_fail(m->diag, "TASK_BOUND", opt->entry, "mock result exceeds the output envelope") + 1;
  if (puts(buf) == EOF) return diag_fail(m->diag, "IO", opt->entry, "cannot write mock result") + 2;
  return flush_stdout(m->diag);
}

static int mjs_path(const char *path) {
  size_t n = strlen(path);
  return n > 4 && !strcmp(path + n - 4, ".mjs");
}

static int executable(const Options *opt, Machine *m, uint32_t index,
                      const TaskBudget *b, FILE *reply) {
  if (opt->runtime || !mjs_path(opt->out_path) || index >= m->def_count ||
      !task_entry(m, m->defs[index].type))
    return diag_fail(m->diag, "WASM_ENTRY", opt->entry, "select one Entry and a .mjs output") + 1;
  Flow *f = NULL;
  if (!flow_compile(m, index, b, &f)) return 1;
  int status = flow_file(m, f, opt->out_path, opt->command == CMD_SCAN, opt->bytes, reply);
  flow_free(f);
  return status || opt->command != CMD_SCAN ? status : flush_stdout(m->diag);
}

/* Evaluation and emission use the same admission check. */
static int run_target(const Options *opt, Machine *machine, Diag *diag, FILE *reply) {
  IrProgram prog;
  FILE *out;
  size_t i;
  int ok = 1;
  int tasks = 0;
  unsigned entries = 0;
  uint32_t index = UINT32_MAX;
  TaskBudget selected = {0};
  for (uint32_t d = 0; d < machine->def_count; ++d) {
    TaskBudget b;
    if (!task_budget(machine, d, &b)) return 1;
    if (b.wall_ms) {
      if (task_entry(machine, machine->defs[d].type) &&
          !flow_compile(machine, d, &b, NULL)) return 1;
      tasks = 1;
      if (task_entry(machine, machine->defs[d].type)) {
        ++entries;
        if (opt->command == CMD_BUILD && !opt->entry) {
          selected = b;
          index = d;
        }
      }
      if (opt->entry && !strcmp(opt->entry, machine->defs[d].name)) {
        selected = b;
        index = d;
      }
    }
  }
  if (!lower_program(machine, &prog)) return 1;
  for (i = 0; i < prog.func_count; i++) {
    IrBudget max;
    const char *failure = ir_verify(&prog.funcs[i], &max);
    if (failure) {
      diag_fail(diag, failure, prog.funcs[i].name, "cannot prove this entry safe for every input");
      return 1;
    }
  }
  machine->fuel = EVAL_FUEL_STEPS;
  switch (opt->command) {
    case CMD_MOCK:
      return run_mock(opt, machine, index, &selected);
    case CMD_BOUNDS:
      if (!selected.wall_ms)
        return diag_fail(diag, "TASK_BOUND", opt->entry, "expected a bounded Task or Entry") + 1;
      printf("P=%u W=%ums\n", selected.prompts, selected.wall_ms);
      return flush_stdout(diag);
    case CMD_IR:
      ir_print(&prog, stdout);
      return flush_stdout(diag);
    case CMD_ABI:
      for (i = 0; i < prog.func_count && ok; i++) ok = target_abi_line(&prog.funcs[i], stdout, stderr);
      if (fflush(stdout) != 0 || ferror(stdout)) return diag_fail(diag, "IO", NULL, "cannot write output") + 2;
      if (!ok) return diag_fail(diag, "WASM_ABI", NULL, "cannot format ABI signature") + 1;
      return 0;
    case CMD_CHECK:
      if (reply) return fputs("ok\n", reply) == EOF ? 2 : 0;
      if (puts("ok") == EOF) return diag_fail(diag, "IO", NULL, "cannot write output") + 2;
      return flush_stdout(diag);
    case CMD_EVAL:
      if (selected.wall_ms)
        return diag_fail(diag, "TASK_COHERENCE", opt->entry, "use mock to observe a Task result") + 1;
      return eval_command(machine, &prog, opt->entry, opt->args, opt->arg_count, stdout);
    case CMD_SCAN:
      return executable(opt, machine, index, &selected, NULL);
    case CMD_BUILD:
      if (opt->entry || mjs_path(opt->out_path)) {
        if (!opt->entry && entries != 1) index = UINT32_MAX;
        return executable(opt, machine, index, &selected, reply);
      }
      if (tasks && !prog.func_count)
        return diag_fail(diag, "REFUSE_RESIDUAL", NULL, "Task and Entry have no scalar Wasm ABI") + 1;
      break;
  }
  out = fopen(opt->out_path, "wb");
  if (out == NULL) return diag_fail(diag, "IO", NULL, "cannot write '%s'", opt->out_path) + 2;
  ok = target_write(&prog, opt->runtime ? TARGET_PART_RUNTIME : TARGET_PART_MAIN, out, stderr);
  {
    int write_err = ferror(out);
    int close_err = fclose(out) != 0;
    if (write_err || close_err) {
      if (ok) diag_fail(diag, "IO", NULL, "cannot write '%s'", opt->out_path);
      return 2;
    }
  }
  return ok ? 0 : 1;
}

static int run_source(const Options *opt, Arena *arena, Diag *diag,
                      const char *text, size_t len, FILE *reply) {
  DeclList decls;
  if (!front_load(arena, opt->prog_path, text, len, &decls, diag)) return 1;
  Machine machine;
  if (!check_program(arena, &decls, &machine, diag)) return 1;
  return run_target(opt, &machine, diag, reply);
}

const char *compiler_tool(int build, const char *source, size_t len,
                          const char *entry, FILE *out) {
  Options opt = {0};
  opt.command = build ? CMD_BUILD : CMD_CHECK;
  opt.entry = entry;
  opt.prog_path = "source.lang";
  opt.out_path = "reply.mjs";
  Arena arena;
  Diag diag;
  diag_init(&diag);
  arena_init(&arena, ARENA_LIMIT_BYTES);
  int status = run_source(&opt, &arena, &diag, source, len, out);
  arena_release(&arena);
  return status ? (diag.set ? diag.code : "IO") : NULL;
}

int main(int argc, char **argv) {
  if ((argc == 2 && !strcmp(argv[1], "mcp")) ||
      (argc == 4 && !strcmp(argv[1], "--db") && !strcmp(argv[3], "mcp"))) {
    if (signal(SIGPIPE, SIG_IGN) == SIG_ERR) return 2;
    return mcp_run(argc == 4 ? argv[2] : NULL, stdin, stdout);
  }
  int storage = db_command(argc, argv);
  if (storage != -1) return storage;
  Diag diag;
  diag_init(&diag);
  Options opt;
  if (!parse_options(argc, argv, &opt, &diag)) {
    diag_print(&diag, stderr);
    return usage(stderr);
  }
  Arena arena;
  arena_init(&arena, ARENA_LIMIT_BYTES);
  char *text = NULL;
  size_t len = 0;
  int status = read_source(&arena, opt.prog_path, &text, &len, &diag)
               ? run_source(&opt, &arena, &diag, text, len, NULL) : 2;
  arena_release(&arena);
  if (status != 0 && diag.set) diag_print(&diag, stderr);
  return status;
}
