/* Bounded, independent source oracle for the offline runner. */
#include "front/check.h"
#include "front/front.h"
#include "front/mock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Arena arena;
static Machine m;
static Diag diag;
static unsigned worlds, runs, assertions;
static const char *subject, *schedule;

static void require(int ok, const char *why) {
  ++assertions;
  if (ok) return;
  fprintf(stderr, "S5 failure in %s at run %u, %s\n%.512s\n", subject, runs, why, schedule);
  if (diag.set) diag_print(&diag, stderr);
  exit(1);
}

static void load_program(const char *file) {
  subject = file;
  schedule = "";
  DeclList decls = {0};
  char *source;
  size_t n;
  arena_init(&arena, (size_t)1 << 30);
  diag_init(&diag);
  require(read_source(&arena, file, &source, &n, &diag) &&
          front_load(&arena, file, source, n, &decls, &diag) &&
          check_program(&arena, &decls, &m, &diag), "check program");
}

static void load_source(const char *label, const char *source) {
  subject = label;
  schedule = "";
  DeclList decls = {0};
  arena_init(&arena, (size_t)1 << 30);
  diag_init(&diag);
  require(front_load(&arena, label, source, strlen(source), &decls, &diag) &&
          check_program(&arena, &decls, &m, &diag), "check inline program");
}

static uint32_t id(const char *name) {
  for (uint32_t i = 0; i < m.def_count; ++i)
    if (m.defs[i].origin == ORIGIN_PROGRAM && !strcmp(name, m.defs[i].name)) return i;
  require(0, name);
  return 0;
}

static const Value *value(const char *name) {
  const Value *v = def_value(&m, id(name));
  require(v && !diag.set, name);
  return v;
}

static const Value *pair(const Value *x, const Value *y) {
  return val_make(&m, OP_PAIR, 0, 2, x, y, NULL);
}

static MockReport run(const char *name, const char *world, const Value *want) {
  subject = name;
  schedule = world;
  uint32_t i = id(name);
  TaskBudget b;
  MockReport report;
  ++runs;
  require(task_budget(&m, i, &b) && b.wall_ms, "static budget");
  require(mock_run(&m, i, &b, world, strlen(world), 0, NULL, &report), "run");
  require(!diag.set && report.result && conv_values(&m, 0, report.result, want), "typed result");
  require(report.started == report.terminals + report.cancelled && report.started <= b.prompts,
          "exactly one disposition per logical turn");
  require(report.events <= b.events && report.finished <= report.settled &&
          report.settled <= report.charged_ms && report.charged_ms <= b.wall_ms, "bounds");
  return report;
}

static void grid(void) {
  static const unsigned orders[][3] = {
    {4, 8, 9}, {4, 9, 8}, {8, 4, 9}, {8, 9, 4}, {9, 4, 8}, {9, 8, 4}
  };
  const char *ok[] = {"okA", "okB", "exact"};
  const char *fault[] = {"refused", "denied", "broken"};
  const char *races[] = {"leftRace", "rightRace", "reorderedRace"};
  static char world[512];
  for (unsigned p = 0; p < 6; ++p) {
    const unsigned *ids = orders[p];
    for (unsigned code = 0; code < 27; ++code) {
      load_program("test/s5/turns.lang");
      unsigned t[] = {code % 3, code / 3 % 3, code / 9};
      unsigned winner = 0, last = 0;
      for (unsigned j = 1; j < 3; ++j) {
        if (t[j] < t[winner] || (t[j] == t[winner] && ids[j] < ids[winner])) winner = j;
        if (t[j] > t[last] || (t[j] == t[last] && ids[j] > ids[last])) last = j;
      }
      for (unsigned mask = 0; mask < 8; ++mask) {
        const char *result[3];
        for (unsigned j = 0; j < 3; ++j) result[j] = mask & (1u << j) ? fault[j] : ok[j];
        snprintf(world, sizeof world,
                 "turn %u bot c 99\nturn %u bot a 99\nturn %u bot b 99\n"
                 "at %u %u %s\nat %u %u %s\nat %u %u %s\n",
                 ids[2], ids[0], ids[1], ids[1], t[1], result[1], ids[0], t[0], result[0],
                 ids[2], t[2], result[2]);
        ++worlds;
        for (unsigned j = 0; j < 3; ++j) {
          MockReport r = run(races[j], world, value(result[winner]));
          require(r.started == 3 && r.terminals == 1 && r.cancelled == 2, "race settlement");
          require(r.stamp == ids[winner] && r.finished == t[winner] && r.settled == t[winner] + 3u,
                  "stable completion and capped cleanup");
        }
        const Value *x = value(result[0]), *y = value(result[1]), *z = value(result[2]);
        const Value *xyz = pair(x, pair(y, z));
        MockReport l = run("joined", world, xyz);
        MockReport r = run("regrouped", world, xyz);
        require(l.finished == t[last] && l.stamp == ids[last] && r.stamp == l.stamp &&
                r.finished == l.finished && l.terminals == 3 && r.terminals == 3, "join stamp");
        const Value *xy = pair(x, y);
        l = run("two", world, xy);
        r = run("reverseTwo", world, xy);
        require(l.terminals == 2 && r.terminals == 2 && l.stamp == r.stamp &&
                l.finished == r.finished, "swap preserves assignments");
      }
      arena_release(&arena);
    }
  }
}

static void stream(void) {
  load_program("test/s5/turns.lang");
  const char *s = "turn 1 bot a 20\nat 1 0 d1\nat 1 1 replaced\nat 1 1 d2\nat 1 1 tool\n"
                  "at 1 2 okA\nat 1 2 broken\nat 1 3 d1\n";
  MockReport r = run("watched", s, pair(value("expectedEvents"), value("okA")));
  require(r.events == 4 && r.terminals == 1 && r.finished == 2, "one pass through terminal");
  require(r.preview.len == strlen("x水") && !memcmp(r.preview.data, "x水", r.preview.len),
          "replacement, append and notice");
  r = run("x", "turn 1 bot a 0\nat 1 0 d1\nat 1 0 d2\nat 1 0 exact\n", value("exact"));
  require(r.preview.len == strlen("é水") && !memcmp(r.preview.data, "é水", r.preview.len),
          "provisional UTF-8 differs from the authoritative reply");
  run("x", "turn 1 bot a 0\nat 1 1 large\n", value("over"));
  run("noticeTask", "turn 1 bot b 0\nat 1 0 tool\nat 1 1 refused\n", value("expectedTool"));
  run("one", "turn 1 bot a 0\nat 1 0 exact\n", value("exact"));
  run("narrow", "turn 1 bot a 0\nat 1 0 tool\nat 1 0 exact\n", value("over"));
  r = run("one", "turn 1 bot a 0\nat 1 0 emptyDelta\nat 1 0 exact\n", value("over"));
  require(!r.events && r.terminals == 1, "no notice slots");
  s = "turn 7 bot a 4\nat 7 1 exactEvent\nat 7 1 exactEvent\nat 7 1 exactEvent\n"
      "at 7 1 exactEvent\nat 7 1 exact\n";
  r = run("x", s, value("exact"));
  require(r.events == 4 && r.preview.len == 16 && r.terminals == 1, "separate terminal");
  s = "turn 7 bot a 4\nat 7 1 exactEvent\nat 7 1 exactEvent\nat 7 1 exactEvent\n"
      "at 7 1 exactEvent\nat 7 1 emptyDelta\nat 7 1 exact\n";
  r = run("x", s, value("over"));
  require(r.events == 4 && r.terminals == 1 && r.stamp == 7, "fifth notice exceeds cap");
  r = run("x", "turn 1 bot a 0\nat 1 1 wide\nat 1 2 exact\n", value("over"));
  require(!r.events && !r.preview.len && r.finished == 1, "oversize before dispatch");
  r = run("x", "turn 1 bot a 99\n", value("timed"));
  require(r.finished == 10 && r.settled == 13, "deadline and cleanup");
  run("x", "turn 1 bot a 0\nat 1 10 okA\n", value("timed"));
  run("x", "turn 1 bot a 0\nat 1 9 okA\n", value("okA"));
  const char *terminals[] = {"refused", "timed", "over", "limited", "denied", "unavailable",
                             "cancelled", "broken", "malformed", "lost", "process", "unknown", "okA"};
  for (size_t i = 0; i < sizeof terminals / sizeof *terminals; ++i) {
    char world[128];
    snprintf(world, sizeof world, "turn 1 bot a 0\nat 1 0 %s\nat 1 0 okB\n", terminals[i]);
    r = run("request", world, value(terminals[i]));
    require(!r.events && r.terminals == 1, "zero notices and one terminal");
  }
  arena_release(&arena);
}

static void settlement(void) {
  load_program("test/s5/turns.lang");
  /* No assignment exists for the loser's continuation. */
  const char *s = "turn 5 bot a 1\nturn 2 bot b 999\nat 5 1 refused\nat 2 2 denied\n";
  MockReport r = run("early", s, value("refused"));
  require(r.started == 2 && r.cancelled == 1 && r.finished == 1 && r.settled == 4,
          "early failure wins without running a losing continuation");
  r = run("immediate", "turn 8 bot a 99\nat 8 0 okA\n", value("denied"));
  require(r.started == 1 && !r.terminals && r.cancelled == 1 && !r.finished && r.settled == 3,
          "ready turn starts before the pure completion settles");
  s = "turn 5 bot a 99\nturn 2 bot b 1\nturn 8 bot c 2\n"
      "at 5 8 okA\nat 2 1 denied\nat 8 1 broken\n";
  r = run("afterRace", s, value("broken"));
  require(r.finished == 2 && r.settled == 4 && r.stamp == 8 && r.cancelled == 1,
          "loser cleanup cannot delay the winning continuation");
  s = "turn 2 bot b 0\nat 2 3 denied\n";
  run("unitLeft", s, value("denied"));
  s = "turn 5 bot a 4\nat 5 2 okA\n";
  const char *units[] = {"unitRight", "bothUnitLeft", "bothUnitRight"};
  for (unsigned j = 0; j < 3; ++j) {
    r = run(units[j], s, value("okA"));
    require(r.finished == 2 && r.stamp == 5 && r.started == 1, "unit preserves completion");
  }
  const Value *xy = pair(value("denied"), value("refused"));
  run("duplicate", "turn 7 bot a 1\nturn 3 bot a 1\nat 3 1 refused\nat 7 1 denied\n", xy);
  /* Transport the equal-looking occurrences as well as the operands.
     The per-id schedule, including the tie, is unchanged. */
  run("swapDuplicate", "turn 3 bot a 1\nturn 7 bot a 1\nat 3 1 refused\nat 7 1 denied\n", xy);
  arena_release(&arena);
}

static void invalid_worlds(void) {
  const char *bad[] = {
    "turn 2 bot a 1\nturn 2 bot b 0\n",
    "turn 2 bot a 1\nat 2 2 okA\nat 2 1 d1\n",
    "turn 2 bot a 1\nat 3 2 okA\n",
    "turn 2 bot a 1\nat 2 2 a\n",
    "turn 2 a bot 1\n", "turn 2 bot a -4\n",
    "turn 4294967296 bot a 0\n", "turn 0 bot a 0\n",
    "turn 2 bot a 1\nat 2 0 gone\n", "turn 2 bot a 1 extra\n",
    "turn 2 bot a 1\nat 2 0 okA unexpected\n", "turn 2 bot a\n", "bogus\n"
  };
  for (size_t j = 0; j < sizeof bad / sizeof *bad; ++j) {
    load_program("test/s5/turns.lang");
    uint32_t i = id("x");
    schedule = bad[j];
    TaskBudget b;
    MockReport r;
    require(task_budget(&m, i, &b), "invalid schedule budget");
    require(!mock_run(&m, i, &b, schedule, strlen(schedule), 0, NULL, &r) &&
            !r.started && diag.set && !strcmp(diag.code, "MOCK_WORLD"), "refuse before dispatch");
    arena_release(&arena);
  }
}

static void maxima(void) {
  load_program("test/s5/bounds.lang");
  TaskBudget b;
  uint32_t i = id("longest");
  require(task_budget(&m, i, &b) && b.prompts == 1 && b.wall_ms == UINT32_MAX,
          "exact wall bound");
  MockReport r = run("longest", "turn 4294967295 agent question 4294967295\n", value("expired"));
  require(r.stamp == UINT32_MAX && r.finished == 2147483647u && r.settled == 4294947291u,
          "maximum stamp and deadline with capped cleanup");
  char turns[4096];
  size_t len = 0;
  for (unsigned j = 64; j; --j) {
    int bytes = snprintf(turns + len, sizeof turns - len, "turn %u agent question 99\n", j);
    require(bytes > 0 && (size_t)bytes < sizeof turns - len, "maximum occurrence table");
    len += (size_t)bytes;
  }
  r = run("sixtyFour", turns, value("expired"));
  require(r.started == 64 && r.terminals == 1 && r.cancelled == 63 &&
          r.stamp == 1 && r.finished == 10 && r.settled == 13, "64 simultaneous deadlines");
  i = id("sixtyFour");
  require(task_budget(&m, i, &b) && b.prompts == 64, "exact prompt budget");
  snprintf(turns + len, sizeof turns - len, "turn 65 agent question 0\n");
  require(!mock_run(&m, i, &b, turns, strlen(turns), 0, NULL, &r) && !r.started &&
          diag.set && !strcmp(diag.code, "MOCK_WORLD"), "refuse occurrence 65 before dispatch");
  arena_release(&arena);

  load_program("test/s5/turns.lang");
  static char bulk[90000];
  size_t n = (size_t)snprintf(bulk, sizeof bulk, "turn 1 bot a 0\n");
  for (unsigned i = 0; i < 4096; ++i)
    n += (size_t)snprintf(bulk + n, sizeof bulk - n, "at 1 1 exactEvent\n");
  require(n + 64 < sizeof bulk, "maximum stream fixture");
  snprintf(bulk + n, sizeof bulk - n, "at 1 2 exact\n");
  r = run("full", bulk, value("exact"));
  require(r.events == 4096 && r.preview.len == 16384 && r.terminals == 1, "all slots accepted");
  snprintf(bulk + n, sizeof bulk - n, "at 1 1 emptyDelta\nat 1 2 exact\n");
  r = run("full", bulk, value("over"));
  require(r.events == 4096 && r.terminals == 1 && r.finished == 1, "no slot 4097");
  arena_release(&arena);

  static char text[65538];
  memset(text, 'a', 65536);
  char *args[65];
  for (unsigned i = 0; i < 65; ++i) args[i] = text;
  load_program("test/s5/entry.lang");
  i = id("maxEcho");
  require(task_budget(&m, i, &b) && b.prompts == 0 && b.wall_ms == 4214370, "full entry budget");
  require(mock_run(&m, i, &b, "", 0, 64, args, &r) && !diag.set && !r.started &&
          val_is(r.result, OP_CTOR) && r.result->args[0]->kind == VAL_TEXT &&
          r.result->args[0]->text.len == 65536 && r.charged_ms <= b.wall_ms &&
          r.charged_ms >= 64u * 65537u, "full input and byte budgets");
  ++runs;
  require(!mock_run(&m, i, &b, "", 0, 65, args, &r) && !r.started &&
          diag.set && !strcmp(diag.code, "INPUT_LIMIT"), "argument 65");
  diag_init(&diag);
  text[65536] = 'b';
  require(!mock_run(&m, i, &b, "", 0, 1, args, &r) && !r.started &&
          diag.set && !strcmp(diag.code, "INPUT_LIMIT"), "byte 65537");
  arena_release(&arena);
}

static void review_regressions(void) {
  /* OP_TASK_CELL is unprintable in surface syntax, and TASK_COHERENCE for output. */
  load_source("taskcell-print",
    "def x : Task Nat := done 1\n"
    "def p : Path (Task Nat) (then x done) x := thenRight Nat x\n");
  const Value *pv = value("p");
  char pbuf[512];
  int unprintable = 0;
  require(!value_print(&m, NULL, 0, pv, pbuf, sizeof pbuf) && !diag.set,
          "value_print refuses OP_TASK_CELL without error");
  require(!value_print_kind(&m, NULL, 0, pv, pbuf, sizeof pbuf, &unprintable) &&
          unprintable && !diag.set, "value_print_kind flags OP_TASK_CELL unprintable");
  require(!value_print_output(&m, pv, pbuf, sizeof pbuf) &&
          diag.set && !strcmp(diag.code, "TASK_COHERENCE"),
          "value_print_output refuses OP_TASK_CELL with TASK_COHERENCE");
  arena_release(&arena);

  /* Iterative compare_data preserves firstAssoc and refl on 2005-element right and left spines. */
  load_source("deep-compare",
    "def xs1 : List Nat := fold (fun xs => cons 1 xs) nil 2005\n"
    "def xs1b : List Nat := fold (fun xs => cons 1 xs) nil 2005\n"
    "def xs2 : List Nat := fold (fun xs => cons 1 xs) nil 2006\n"
    "def ys : List Nat := cons 0 nil\n"
    "def lhs : Task (List Nat) := first (first (done xs1) (done xs2)) (done ys)\n"
    "def rhs : Task (List Nat) := first (done xs1) (first (done xs2) (done ys))\n"
    "def assocProof : Path (Task (List Nat)) lhs rhs := firstAssoc (List Nat) (done xs1) (done xs2) (done ys)\n"
    "def eqA : Task (List Nat) := first (done xs1) (done xs1)\n"
    "def eqB : Task (List Nat) := first (done xs1) (done xs1b)\n"
    "def reflProof : Path (Task (List Nat)) eqA eqB := fun (i : I) => eqA\n"
    "cell Snoc := sEmpty | sPush (init : Snoc) (last : Nat)\n"
    "def s0 : Snoc := sEmpty\n"
    "def s1 : Snoc := fold (fun s => sPush s 1) sEmpty 2005\n"
    "def s2 : Snoc := fold (fun s => sPush s 1) sEmpty 2006\n"
    "def slhs : Task Snoc := first (first (done s1) (done s2)) (done sEmpty)\n"
    "def srhs : Task Snoc := first (done s1) (first (done s2) (done sEmpty))\n"
    "def sProof : Path (Task Snoc) slhs srhs := firstAssoc Snoc (done s1) (done s2) (done sEmpty)\n"
    "cell FlagSnoc := fsNil | fsPush (prev : FlagSnoc) (flag : Flag)\n"
    "def mkFlagSnoc : Nat -> FlagSnoc := fun n => fold (fun s => fsPush s flagYes) fsNil n\n"
    "def deepFlags : FlagSnoc := mkFlagSnoc 2100\n"
    "def deepFlagSnoc : Task FlagSnoc := done deepFlags\n"
    "def deepFlagPath : Path FlagSnoc deepFlags deepFlags := fun (i : I) => deepFlags\n");
  run("lhs", "", value("ys"));
  run("rhs", "", value("ys"));
  run("eqA", "", value("xs1"));
  run("eqB", "", value("xs1"));
  run("slhs", "", value("s0"));
  run("srhs", "", value("s0"));
  run("deepFlagSnoc", "", value("deepFlags"));
  arena_release(&arena);

  /* Monotonic completion sequence preserves bothLeft/bothRight and join stamp on offset-0 turns. */
  load_source("join-seq",
    "def bot := Codex \"mock\" ReadOnly\n"
    "def a := prompt \"A\"\n"
    "def b := prompt \"B\"\n"
    "def c := prompt \"C\"\n"
    "def lim := limits (millis 10) (bytes 12) (bytes 4) 4 (millis 3)\n"
    "def okA := Ok Reply Fault (reply \"ok\" (counts none none none none none))\n"
    "def denied := Err Reply Fault Denied\n"
    "def broken := Err Reply Fault (Broken Transport)\n"
    "def x := ask bot a lim\n"
    "def y := ask bot b lim\n"
    "def z := ask bot c lim\n"
    "def rhs : Task (Result Reply Fault) := then x (fun _ => y)\n"
    "def lhsLeft : Task (Result Reply Fault) := then x (fun _ => map second (both (done unit) y))\n"
    "def lhsRight : Task (Result Reply Fault) := then x (fun _ => map first (both y (done unit)))\n"
    "def lawLeft : Path (Task (Result Reply Fault)) lhsLeft rhs :=\n"
    "  cong (fun (t : Task (Result Reply Fault)) => then x (fun _ => t)) (bothLeft (Result Reply Fault) y)\n"
    "def lawRight : Path (Task (Result Reply Fault)) lhsRight rhs :=\n"
    "  cong (fun (t : Task (Result Reply Fault)) => then x (fun _ => t)) (bothRight (Result Reply Fault) y)\n"
    "def seqJoin : Task (Prod (Result Reply Fault) (Result Reply Fault)) :=\n"
    "  both (then x (fun _ => y)) z\n");
  const char *w_unit = "turn 10 bot a 0\nturn 2 bot b 0\nat 10 3 okA\nat 2 0 denied\n";
  MockReport r = run("rhs", w_unit, value("denied"));
  require(r.finished == 3 && r.stamp == 2, "rhs zero-offset stamp");
  r = run("lhsLeft", w_unit, value("denied"));
  require(r.finished == 3 && r.stamp == 2, "bothLeft preserves zero-offset stamp");
  r = run("lhsRight", w_unit, value("denied"));
  require(r.finished == 3 && r.stamp == 2, "bothRight preserves zero-offset stamp");
  const char *w_join = "turn 10 bot a 0\nturn 2 bot b 0\nturn 5 bot c 0\n"
                       "at 10 3 okA\nat 2 0 denied\nat 5 3 broken\n";
  r = run("seqJoin", w_join, pair(value("denied"), value("broken")));
  require(r.finished == 3 && r.stamp == 2, "join picks true last completion seq");
  arena_release(&arena);

  /* Nested non-concrete Kan payloads in world files fail with MOCK_WORLD before dispatch. */
  load_source("nested-kan-world",
    "def bot := Codex \"mock\" ReadOnly\n"
    "def a := prompt \"A\"\n"
    "def b := prompt \"B\"\n"
    "def lim := limits (millis 10) (bytes 12) (bytes 4) 4 (millis 3)\n"
    "def final := reply \"ok\" (counts none none none none none)\n"
    "def okA := Ok Reply Fault final\n"
    "def badReply : Reply := hcomp Reply i0 (fun (i : I) => []) final\n"
    "def badOk : Result Reply Fault := Ok Reply Fault badReply\n"
    "def badDelta : Event := Delta (promptText (hcomp Prompt i0 (fun (i : I) => []) a))\n"
    "def badErr : Result Reply Fault := Err Reply Fault (hcomp Fault i0 (fun (i : I) => []) Refused)\n"
    "def x := ask bot a lim\n"
    "def y := ask bot b lim\n"
    "def two := both x y\n"
    "def race := first x y\n");
  const char *bad_nested[] = {
    "turn 1 bot a 0\nturn 2 bot b 0\nat 1 0 okA\nat 2 1 badOk\n",
    "turn 1 bot a 0\nturn 2 bot b 0\nat 1 0 okA\nat 2 1 badDelta\n",
    "turn 1 bot a 0\nturn 2 bot b 0\nat 1 0 okA\nat 2 1 badErr\n"
  };
  const char *targets[] = {"two", "race"};
  for (size_t ti = 0; ti < 2; ++ti) {
    diag_init(&diag);
    uint32_t idx = id(targets[ti]);
    TaskBudget tb;
    require(task_budget(&m, idx, &tb), "nested kan world budget");
    for (size_t wi = 0; wi < 3; ++wi) {
      MockReport mr;
      diag_init(&diag);
      schedule = bad_nested[wi];
      require(!mock_run(&m, idx, &tb, schedule, strlen(schedule), 0, NULL, &mr) &&
              !mr.started && diag.set && !strcmp(diag.code, "MOCK_WORLD"),
              "refuse non-concrete nested world payload before dispatch");
    }
  }
  arena_release(&arena);

  /* NULL world pointer with nonzero or zero length must not crash or trigger UB. */
  load_program("test/s5/turns.lang");
  uint32_t ei = id("emptyTurn");
  TaskBudget eb;
  MockReport er;
  require(task_budget(&m, ei, &eb), "emptyTurn budget");
  require(!mock_run(&m, ei, &eb, NULL, 5, 0, NULL, &er) && !er.started &&
          diag.set && !strcmp(diag.code, "MOCK_WORLD"), "NULL world with len > 0");
  diag_init(&diag);
  require(mock_run(&m, ei, &eb, NULL, 0, 0, NULL, &er) && !diag.set &&
          !er.started && er.result, "NULL world with len == 0");
  ++runs;
  arena_release(&arena);
}

int main(void) {
  stream();
  settlement();
  invalid_worlds();
  maxima();
  review_regressions();
  grid();
  require(worlds == 1296 && runs >= 7u * worlds, "grid coverage");
  printf("S5 mock: %u grid worlds, %u completed evaluations, %u assertions\n", worlds, runs, assertions);
  return 0;
}
