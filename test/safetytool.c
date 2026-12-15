/* R1 must fail closed at each boundary. The good controls have the
   same shape as the bad ones. No fixture needs an actual engine trap. */
#include <stdlib.h>
#include <string.h>

#include "target.h"

static unsigned checks;
static unsigned proof_failures;

static void require(int ok, const char *test) {
  checks++;
  if (!ok) {
    fprintf(stderr, "safety: %s\n", test);
    exit(1);
  }
}

static void expect(const IrFunc *fn, const char *reason) {
  IrBudget budget;
  const char *actual = ir_verify(fn, &budget);
  if (reason && actual && !strcmp(reason, actual)) {
    checks++;
    return;
  }
  if (reason || actual) {
    fprintf(stderr, "proof: %s expected %s, got %s\n", fn->name,
            reason ? reason : "ok", actual ? actual : "ok");
    proof_failures++;
  }
  checks++;
}

static IrExpr literal(uint64_t n) {
  IrExpr v = {0};
  v.kind = IR_EXPR_CONST;
  v.value = n;
  return v;
}

static void mutations(const IrFunc *fn, const unsigned char *pat, size_t size,
                      size_t offset, const unsigned char *bad, size_t count) {
  IrProgram prog = {fn, 1};
  unsigned char bytes[8192];
  size_t i, n;
  FILE *tmp = tmpfile();
  require(tmp && target_write(&prog, TARGET_PART_MAIN, tmp, stderr), "emit control");
  rewind(tmp);
  n = fread(bytes, 1, sizeof bytes, tmp);
  require(n && n < sizeof bytes && !ferror(tmp), "read module");
  fclose(tmp);
  require(target_scan(&prog, bytes, n, stderr), "scan control");
  require(!target_scan(&prog, bytes, n - 1u, NULL), "truncated module");
  for (i = n; i && (i - 1u + size > n || memcmp(bytes + i - 1u, pat, size)); i--) {}
  require(i && offset < size, "instruction not found");
  for (size_t j = 0; j < count; j++) {
    bytes[i - 1u + offset] = bad[j];
    require(!target_scan(&prog, bytes, n, NULL), "accepted modified module");
  }
}

/* Three independent, identically ranged arguments. Evidence for x+y
   cannot license x+z or x*y. Moving it outside its guard must fail too. */
static void witness_controls(void) {
  IrExpr zero = literal(0), reg[5] = {{0}}, guard = {0}, token, add = {0};
  IrStmt choose = {0}, mint = {0}, use = {0}, skip = {0}, ret = {0};
  const IrStmt *code[] = {&choose, &ret}, *overflow[] = {&skip}, *valid[] = {&mint, &use};
  IrScalar params[3] = {IR_SCALAR_NAT, IR_SCALAR_NAT, IR_SCALAR_NAT};
  uint64_t bounds[3] = {0};
  IrFunc f = {0};
  f.name = "guarded";
  f.param_count = 3;
  f.params = params;
  f.bounds = bounds;
  f.local_count = 5;
  f.body.items = code;
  f.body.count = 2;
  for (unsigned i = 0; i < 5; i++) {
    reg[i].kind = IR_EXPR_LOCAL;
    reg[i].local = i;
  }
  guard.kind = IR_EXPR_BINARY;
  guard.op = IR_OP_ADD_CARRY;
  guard.left = &reg[0];
  guard.right = &reg[1];
  token = guard;
  token.kind = IR_EXPR_PROOF;
  add = guard;
  add.op = IR_OP_ADD;
  add.proof = &reg[3];
  choose.kind = IR_STMT_IF;
  choose.expr = &guard;
  choose.body.items = overflow;
  choose.body.count = 1;
  choose.otherwise.items = valid;
  choose.otherwise.count = 2;
  mint.kind = use.kind = skip.kind = IR_STMT_SET;
  mint.local = 3;
  mint.expr = &token;
  use.local = skip.local = 4;
  use.expr = &add;
  skip.expr = &zero;
  ret.kind = IR_STMT_RETURN;
  ret.expr = &reg[4];
  expect(&f, NULL);
  add.right = &reg[2];
  expect(&f, "REFUSE_OVERFLOW");
  add.right = &reg[1];
  add.op = IR_OP_MUL;
  expect(&f, "REFUSE_OVERFLOW");
  add.op = IR_OP_ADD;
  guard.right = &reg[2];
  expect(&f, "REFUSE_EVIDENCE");
  guard.right = &reg[1];
  choose.body.items = valid;
  choose.body.count = 2;
  expect(&f, "REFUSE_EVIDENCE");
  choose.body.items = overflow;
  choose.body.count = 1;
  add.proof = NULL;
  expect(&f, "REFUSE_OVERFLOW");
}

static void boundary(const char *file) {
  IrExpr count = literal(IR_WORDS), tag = literal(1), addr = {0}, read = {0};
  IrExpr depth[IR_MAX_STACK] = {{0}};
  IrStmt alloc = {0}, loop = {0}, ret = {0};
  const IrExpr *fields[] = {&tag};
  const IrStmt *body[] = {&alloc}, *code[] = {&loop, &ret}, *extra[] = {&loop, &alloc, &ret};
  IrFunc f = {0};
  IrProgram prog = {&f, 1};
  IrBudget max;
  int present;
  uint64_t result;
  f.name = "limit";
  f.local_count = IR_MAX_LOCALS;
  f.body.items = code;
  f.body.count = 2;
  alloc.kind = IR_STMT_ALLOC;
  alloc.local = IR_MAX_LOCALS - 1u;
  alloc.fields = fields;
  alloc.field_count = 1;
  loop.kind = IR_STMT_REPEAT;
  loop.expr = &count;
  loop.body.items = body;
  loop.body.count = 1;
  addr.kind = IR_EXPR_LOCAL;
  addr.local = alloc.local;
  read.kind = IR_EXPR_LOAD;
  read.left = &addr;
  ret.kind = IR_STMT_RETURN;
  ret.expr = &read;
  /* 123 pending left operands plus the five live operands of the
     innermost carry check. The leaf reads the last word of the page. */
  for (unsigned i = 0; i < IR_MAX_STACK - 4u; i++) {
    depth[i].kind = IR_EXPR_BINARY;
    depth[i].op = IR_OP_MUL_CARRY;
    depth[i].left = &tag;
    depth[i].right = ret.expr;
    ret.expr = &depth[i];
  }
  require(!ir_verify(&f, &max) && max.words == IR_WORDS && max.stack == IR_MAX_STACK,
          "exact heap and stack bounds");
  require(ir_eval(&f, NULL, &result, &present) && present && result == 0, "boundary result");
  if (file) {
    FILE *out = fopen(file, "wb");
    require(out && target_write(&prog, TARGET_PART_MAIN, out, stderr) && !fclose(out),
            "boundary module");
  }
  f.body.items = extra;
  f.body.count = 3;
  expect(&f, "REFUSE_HEAP");
  f.body.items = code;
  f.body.count = 2;
  /* The presence bit stays on the operand stack while the payload runs. */
  f.optional = 1;
  ret.present = &tag;
  expect(&f, "REFUSE_STACK");
  f.optional = 0;
  ret.present = NULL;
  {
    /* The whole switch and its arms enclose the selector expression. */
    IrBlock arms[2] = {{0}};
    IrStmt sw = {0};
    const IrStmt *with_switch[] = {&loop, &sw, &ret};
    sw.kind = IR_STMT_SWITCH;
    sw.expr = ret.expr;
    sw.arms = arms;
    sw.arm_count = 2;
    ret.expr = &tag;
    f.body.items = with_switch;
    f.body.count = 3;
    expect(&f, "REFUSE_STACK");
    ret.expr = sw.expr;
    f.body.items = code;
    f.body.count = 2;
  }
  depth[IR_MAX_STACK - 4u] = depth[0];
  depth[IR_MAX_STACK - 4u].right = ret.expr;
  ret.expr = &depth[IR_MAX_STACK - 4u];
  expect(&f, "REFUSE_STACK");
}

int main(int argc, char **argv) {
  IrExpr zero = literal(0), one = literal(1), two = literal(2), top = literal(UINT64_MAX);
  IrExpr l = {0}, x = {0}, load = {0};
  IrStmt ret = {0}, alloc = {0}, sw = {0}, loop = {0}, trap = {0};
  const IrExpr *fields[] = {&one, &top, &zero};
  const IrStmt *stmts[] = {&alloc, &ret};
  IrBlock arms[2] = {{0}};
  IrFunc f = {0};
  IrBudget budget;
  uint64_t arg = 0, result = 0;
  int present = 0;
  const IrScalar param = IR_SCALAR_NAT;
  uint64_t bound = 2;
  boundary(argc == 2 ? argv[1] : NULL);
  witness_controls();
  f.name = "test";
  f.result = IR_SCALAR_NAT;
  f.local_count = 1;
  f.body.items = stmts + 1;
  f.body.count = 1;
  ret.kind = IR_STMT_RETURN;
  ret.expr = &one;
  expect(&f, NULL);
  require(ir_eval(&f, &arg, &result, &present) && present && result == 1, "scalar result");
  f.optional = 1;
  ret.present = &zero;
  expect(&f, "REFUSE_PAYLOAD");
  ret.expr = &zero;
  expect(&f, NULL);
  require(ir_eval(&f, &arg, &result, &present) && !present && !result, "canonical absence");
  ret.present = NULL;
  f.optional = 0;
  ret.expr = &one;
  {
    /* Also reject a different, well-typed constant. A byte search would
       mistake the immediate in the positive controls for an opcode. */
    const unsigned char tail[] = {0x42, 1, 0x0b};
    const unsigned char forbidden[] = {0, 0x11, 0x40, 0x10, 0x6e, 0x29};
    const unsigned char different[] = {0};
    mutations(&f, tail, sizeof tail, 0, forbidden, sizeof forbidden);
    mutations(&f, tail, sizeof tail, 1, different, sizeof different);
    {
      const unsigned char memory[] = {5, 4, 1, 1, 1, 1};
      const unsigned char more[] = {2};
      const unsigned char type[] = {0x60, 0, 1, 0x7e};
      const unsigned char wrong[] = {0x7f};
      const unsigned char export_name[] = {4, 't', 'e', 's', 't', 0, 0};
      const unsigned char rename[] = {'x'};
      mutations(&f, memory, sizeof memory, 5, more, 1);
      mutations(&f, memory, sizeof memory, 0, more, 1);
      mutations(&f, type, sizeof type, 3, wrong, 1);
      mutations(&f, export_name, sizeof export_name, 3, rename, 1);
    }
  }
  f.result = IR_SCALAR_FLAG;
  ret.expr = &two;
  expect(&f, "REFUSE_FLAG");
  f.result = IR_SCALAR_NAT;
  ret.demand = &one;
  expect(&f, "REFUSE_DEMAND");
  ret.demand = NULL;
  x.kind = IR_EXPR_BINARY;
  x.left = &top;
  x.right = &one;
  x.op = IR_OP_ADD;
  ret.expr = &x;
  expect(&f, "REFUSE_OVERFLOW");
  x.op = IR_OP_MUL;
  x.right = &two;
  expect(&f, "REFUSE_OVERFLOW");
  x.op = IR_OP_DIV;
  x.right = &zero;
  expect(&f, "REFUSE_DIVISOR");
  require(!ir_eval(&f, &arg, &result, &present), "division with no proof");
  x.op = IR_OP_MOD;
  expect(&f, "REFUSE_DIVISOR");
  x.right = &one;
  expect(&f, NULL);
  {
    /* Check before arithmetic. A wrap in a carry test or a subtraction
       followed by a clamp would otherwise be hard to spot in the output. */
    const unsigned char carry[] = {0x42, 0x7f, 0x20, 2, 0x7d, 0x56, 0xad};
    const unsigned char clamp[] = {0x5a, 0x1b, 0x20, 2, 0x7d};
    const unsigned char wrap[] = {0x7c};
    x.op = IR_OP_ADD_CARRY;
    mutations(&f, carry, sizeof carry, 4, wrap, 1);
    x.op = IR_OP_SUB;
    mutations(&f, clamp, sizeof clamp, 4, wrap, 1);
  }
  {
    /* Replace the selected 1 with 0. The stack is still well typed, but
       the multiply test would now divide by zero when x is zero. */
    const unsigned char guard[] = {0x42, 1, 0x20, 1, 0x20, 1, 0x50, 0x1b, 0x80};
    const unsigned char none[] = {0};
    x.op = IR_OP_MUL_CARRY;
    x.left = &zero;
    mutations(&f, guard, sizeof guard, 1, none, 1);
    x.left = &top;
  }
  x.kind = IR_EXPR_PROOF;
  x.op = IR_OP_ADD_CARRY;
  expect(&f, "REFUSE_EVIDENCE");
  f.body.items = stmts;
  f.body.count = 2;
  alloc.kind = IR_STMT_ALLOC;
  alloc.fields = fields;
  alloc.field_count = 3;
  l.kind = IR_EXPR_LOCAL;
  load.kind = IR_EXPR_LOAD;
  load.left = &l;
  ret.expr = &load;
  load.field = 1;
  expect(&f, NULL);
  {
    const unsigned char read[] = {0x29, 3, 8};
    const unsigned char other[] = {24, 0};
    mutations(&f, read, sizeof read, 2, other, sizeof other);
  }
  load.field = 3;
  expect(&f, "REFUSE_BOUNDS");
  load.field = 0;
  load.left = &zero;
  expect(&f, "REFUSE_BOUNDS");
  load.left = &l;
  ret.expr = &one;
  sw.kind = IR_STMT_SWITCH;
  sw.arms = arms;
  sw.arm_count = 2;
  sw.expr = &l;
  f.params = &param;
  f.bounds = &bound;
  f.param_count = 1;
  stmts[0] = &sw;
  expect(&f, NULL);
  arg = bound;
  require(!ir_eval(&f, &arg, &result, &present), "invalid case input");
  {
    const unsigned char table[] = {0x0e, 2, 0, 1, 2};
    const unsigned char other[] = {0, 1, 3};
    mutations(&f, table, sizeof table, 4, other, sizeof other);
  }
  bound = 3;
  expect(&f, "REFUSE_INDEX");
  sw.expr = &top;
  expect(&f, "REFUSE_INDEX");
  f.param_count = 0;
  trap.kind = IR_STMT_TRAP;
  stmts[0] = &trap;
  expect(&f, "REFUSE_TRAP");
  loop.kind = IR_STMT_REPEAT;
  loop.counter = 1;
  f.local_count = 2;
  {
    IrExpr count = literal(IR_WORDS);
    const IrStmt *items[] = {&alloc};
    loop.expr = &count;
    loop.body.items = items;
    loop.body.count = 1;
    alloc.field_count = 1;
    stmts[0] = &loop;
    expect(&f, NULL);
    require(!ir_verify(&f, &budget) && budget.words == IR_WORDS, "exact allocation limit");
    require(ir_eval(&f, &arg, &result, &present) && result == 1, "last permitted allocation");
    alloc.field_count = 3;
    expect(&f, "REFUSE_HEAP");
    count.value = UINT64_MAX;
    expect(&f, "REFUSE_LOOP");
  }
  f.body.items = stmts + 1;
  f.body.count = 1;
  f.local_count = IR_MAX_LOCALS;
  expect(&f, NULL);
  f.local_count++;
  expect(&f, "REFUSE_STACK");
  if (proof_failures) return 1;
  printf("safety: %u proof and module controls passed\n", checks);
  return 0;
}
