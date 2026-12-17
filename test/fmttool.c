/* Fixed points and structural round trips across the Parley grammar. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "fmt.h"
#include "front/front.h"

static unsigned parsed, rejected, comments, vectors, assertions;
static const char *subject = "grammar";
static Diag diag;

static void require(int ok, int line, const char *what) {
  if (!ok) {
    fprintf(stderr, "S9 syntax FAIL %s at %d, %s, %s\n", subject, line, what,
            diag.set ? diag.msg : "mismatch");
    exit(1);
  }
  ++assertions;
}
#define EXPECT(x) require((x) != 0, __LINE__, #x)

static int load(Arena *a, const char *s, size_t n, DeclList *list, TriviaList *comments_out) {
  TokenList toks;
  return lex_source_trivia(a, subject, s, n, &toks, comments_out, &diag) &&
         parse_source(a, subject, ORIGIN_PROGRAM, &toks, list, &diag);
}

static const Trivia *comment(const TriviaList *t, size_t *pos) {
  while (*pos < t->count) {
    const Trivia *item = &t->items[(*pos)++];
    if (item->kind == TRIVIA_COMMENT) return item;
  }
  return NULL;
}

static void round_trip(Arena *a, const char *s, size_t n, const char *expected, int corpus) {
  DeclList first = {0}, second = {0};
  TriviaList before = {0}, after = {0};
  FmtBuf x, y;
  diag_init(&diag);
  int valid = load(a, s, n, &first, &before);
  Diag original = diag;
  diag_init(&diag);
  if (!fmt_source(a, subject, s, n, &x, &diag)) {
    EXPECT(corpus && !valid && diag.set && original.set);
    EXPECT(!strcmp(diag.code, original.code) && !strcmp(diag.msg, original.msg));
    EXPECT(diag.line == original.line && diag.col == original.col);
    ++rejected;
    return;
  }
  EXPECT(valid && !diag.set && x.len <= SOURCE_MAX_BYTES);
  EXPECT(!x.len || x.data[x.len - 1] == '\n');
  if (expected) {
    if (x.len != strlen(expected) || (x.len && memcmp(x.data, expected, x.len))) {
      fprintf(stderr, "expected %.300s\ngot %.*s\n", expected, (int)x.len, x.data ? x.data : "");
      EXPECT(0);
    }
  }
  EXPECT(load(a, x.data, x.len, &second, &after));
  EXPECT(fmt_decls_equal(&first, &second));
  size_t i = 0, j = 0;
  const Trivia *orig;
  while ((orig = comment(&before, &i))) {
    const Trivia *moved = comment(&after, &j);
    EXPECT(moved && moved->len == orig->len && !memcmp(moved->text, orig->text, orig->len));
    ++comments;
  }
  EXPECT(!comment(&after, &j));
  EXPECT(fmt_source(a, subject, x.data, x.len, &y, &diag));
  EXPECT(x.len == y.len && (!x.len || !memcmp(x.data, y.data, x.len)));
  if (corpus) ++parsed;
  else ++vectors;
}

static void walk(const char *base) {
  DIR *dir = opendir(base);
  subject = base;
  EXPECT(dir != NULL);
  struct dirent *de;
  char path[1024];
  while ((de = readdir(dir))) {
    if (de->d_name[0] == '.') continue;
    int len = snprintf(path, sizeof path, "%s/%s", base, de->d_name);
    subject = base;
    EXPECT(len > 0 && (size_t)len < sizeof path);
    struct stat st;
    EXPECT(!lstat(path, &st));
    if (S_ISDIR(st.st_mode)) walk(path);
    if (!S_ISREG(st.st_mode) || len < 5 || strcmp(path + len - 5, ".lang")) continue;
    subject = path;
    Arena a;
    char *s;
    size_t n;
    arena_init(&a, (size_t)1 << 30);
    diag_init(&diag);
    EXPECT(read_source(&a, path, &s, &n, &diag));
    round_trip(&a, s, n, NULL, 1);
    arena_release(&a);
  }
  subject = base;
  EXPECT(!closedir(dir));
}

static void vector(const char *s, const char *expected) {
  const char *outer = subject;
  subject = s;
  Arena a;
  arena_init(&a, (size_t)1 << 30);
  round_trip(&a, s, strlen(s), expected, 0);
  arena_release(&a);
  subject = outer;
}

static void grammar(void) {
  vector("", "");
  vector(" \r\n\t \n\n", "");
  vector("\n -- one\r\n\n\n  -- two\n", "-- one\n\n-- two\n");
  vector(" -- head\n\ndef a:= -- inside\n 12 -- end\n\n-- after",
         "-- head\n\n-- inside\n-- end\ndef a := 12\n\n-- after\n");
  vector("def zero:=0000 def max:=18446744073709551615",
         "def zero := 0\ndef max := 18446744073709551615\n");
  vector("def f:=fun (x:Nat)=>fun (y:Nat)=>fun z=>pair x (pair y z)",
         "def f := fun (x y : Nat) z => pair x (pair y z)\n");
  vector("def f := fun (x : Nat) => (fun (x : Text) => x) \"ok\"",
         "def f := fun (x : Nat) => (fun (x : Text) => x) \"ok\"\n");
  vector("def f := fun x => (([x]) y)", NULL);
  vector("def f := fun x => ([]) def g:=fun i=>[ ]",
         "def f := fun x => ([])\ndef g := fun i => []\n");
  vector("def a:=(x:A)*(y:B x)*C x y", "def a := Sigma (x : A) Sigma (y : B x) (C x y)\n");
  vector("def a : (x:A)->(y:A)->(A->B)->C:=f",
         "def a : (x y : A) -> (A -> B) -> C := f\n");
  vector("def f := [(A -> B), (x : T) -> F x, fun x => ([x]), (g @ j)]", NULL);
  vector("cell X : List Nat -> Type 0 := x : X ([1,2]) | y (i:I): X ([]) [~i->x, i->x]",
         "cell X : List Nat -> Type 0 := x : X ([1, 2]) | y (i : I) : X ([]) [ ~i -> x, i -> x ]\n");
  vector("cocell Count (A:Type 0):=gen (head:A)(tail:Count A)",
         "cocell Count (A : Type 0) := gen (head : A) (tail : Count A)\n");
  vector("axiom hole:Nat def rec loop:=loop family Old:=was",
         "axiom hole : Nat\ndef rec loop := loop\nfamily Old := was\n");
  vector("def pairAt := f (x @ i) @ (p @ j) /\\ ~(i \\/ j) \\/ i /\\ (j /\\ k)", NULL);
  vector("def g:=fun x => x @ (u v) @ (x @ j) \\/ (y \\/ z)", NULL);
  vector("def t:=\"\\u6c34\\uD83D\\uDEB2\\u0000\\u001f\\\"\\\\\\/\\t\\r\\b\\f\\n--\"",
         "def t := \"水🚲\\u0000\\u001f\\\"\\\\/\\t\\r\\b\\f\\n--\"\n");
}

/* A product written with * can fit exactly where canonical Sigma needs
   one more level for a grouped argument or a nonatomic result. */
static void depth_pair(const char *head, const char *tail, size_t fits) {
  char s[1400];
  size_t n = strlen(head);
  strcpy(s, head);
  memset(s + n, '~', fits);
  strcpy(s + n + fits, tail);
  vector(s, NULL);
  s[n + fits] = '~';
  strcpy(s + n + fits + 1, tail);
  subject = "canonical nesting";
  Arena a;
  FmtBuf out;
  DeclList list = {0};
  TriviaList trivia = {0};
  diag_init(&diag);
  arena_init(&a, (size_t)1 << 30);
  EXPECT(load(&a, s, strlen(s), &list, &trivia));
  EXPECT(!fmt_source(&a, subject, s, strlen(s), &out, &diag));
  EXPECT(diag.set && !strcmp(diag.code, "FMT_DEPTH"));
  arena_release(&a);
}

/* Check both sides of each precedence boundary. Parentheses around the
   hole make each input unambiguous, including the two meanings of '['. */
static void contexts(void) {
  static const char *terms[] = {
    "a", "001", "\"a\\u0000b\"", "Type 0", "[]", "[a, b]", "f x",
    "p @ i", "i /\\ j", "i \\/ j", "~i", "A -> B", "(x : A) -> B x",
    "(x : A) * B x", "fun x => x", "fun i => [ ~i -> a, i -> b ]",
    "([]) @ f", "([]) -> X", "([]) y", "Sigma (x : T) (F x)"
  };
  static const char *holes[] = {
    "def q := (%s) x", "def q := f (%s)", "def q := (%s) @ i",
    "def q := p @ (%s)", "def q := (%s) /\\ j", "def q := i /\\ (%s)",
    "def q := (%s) \\/ j", "def q := i \\/ (%s)", "def q := ~(%s)",
    "def q := (%s) -> U", "def q := U -> (%s)", "def q := (u : (%s)) -> U",
    "def q := Sigma (u : U) (%s)", "def q := fun u => (%s)",
    "def q := [a, (%s), z]", "def q := fun i => [ (%s) -> x, i -> y ]",
    "def q := fun i => [ i -> (%s) ]", "cell X := a : X (%s) [ i -> a ]",
    "cell X := a : X (fun u => (%s)) [ i -> a ]", "cell X := a (u : (%s))"
  };
  char text[256];
  subject = "precedence contexts";
  for (size_t i = 0; i < sizeof terms / sizeof *terms; ++i) {
    for (size_t j = 0; j < sizeof holes / sizeof *holes; ++j) {
      int n = snprintf(text, sizeof text, holes[j], terms[i]);
      EXPECT(n > 0 && (size_t)n < sizeof text);
      vector(text, NULL);
    }
  }
}

static void limits(void) {
  char *s = malloc(SOURCE_MAX_BYTES + 1);
  subject = "large inputs";
  EXPECT(s != NULL);
  strcpy(s, "def wide := f");
  size_t n = strlen(s);
  for (int i = 0; i < 50000; ++i) {
    s[n++] = ' ';
    s[n++] = 'x';
  }
  s[n] = 0;
  vector(s, NULL);
  strcpy(s, "def big := \"");
  n = strlen(s);
  for (int i = 0; i < 65536; ++i) {
    memcpy(s + n, "\\u0000", 6);
    n += 6;
  }
  s[n++] = '"';
  s[n] = 0;
  vector(s, NULL);
  strcpy(s, "def deep := ");
  n = strlen(s);
  memset(s + n, '~', 990);
  strcpy(s + n + 990, "i0");
  vector(s, NULL);
  subject = "size refusal";
  memset(s, 'x', SOURCE_MAX_BYTES);
  memcpy(s, "def a := ", 9);
  s[SOURCE_MAX_BYTES - 1] = '\n';
  s[SOURCE_MAX_BYTES] = 0;
  vector(s, s);
  memset(s, 'x', SOURCE_MAX_BYTES);
  memcpy(s, "def a:=", 7);
  Arena a;
  FmtBuf out;
  diag_init(&diag);
  arena_init(&a, (size_t)1 << 30);
  EXPECT(!fmt_source(&a, subject, s, SOURCE_MAX_BYTES, &out, &diag));
  EXPECT(diag.set && !strcmp(diag.code, "FMT_SIZE"));
  EXPECT(strstr(diag.msg, "size refusal") != NULL);
  arena_release(&a);
  free(s);
  subject = "small arena";
  diag_init(&diag);
  arena_init(&a, 1);
  EXPECT(!fmt_source(&a, subject, "", 0, &out, &diag));
  EXPECT(diag.set && !strcmp(diag.code, "OOM"));
  EXPECT(strstr(diag.msg, "small arena") != NULL);
  arena_release(&a);
}

int main(void) {
  grammar();
  contexts();
  depth_pair("def p := (x : A) * F ", "i", 997);
  depth_pair("def p := (x : ", "i) * A", 997);
  depth_pair("def f := fun i => ([]) ", "i", 996);
  depth_pair("def f := fun i => [ i -> (x : A) * F ", "i ]", 995);
  limits();
  walk("domain");
  walk("examples");
  walk("test");
  EXPECT(parsed > 200 && rejected > 0 && comments > 0);
  printf("S9 syntax: %u files, %u parse or lex refusals, %u comment spans, "
         "%u vectors, %u assertions\n", parsed, rejected, comments, vectors, assertions);
  return 0;
}
