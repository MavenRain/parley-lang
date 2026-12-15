/* Optional O2 measurement. Build checked graphs in disposable databases.
   Reframe each candidate at its full width. Verify every SHA-384 preimage
   against the writer before timing any algorithm. */
#define _POSIX_C_SOURCE 200809L
#define _DARWIN_C_SOURCE 1
#include <openssl/evp.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "db/internal.h"

#define ALGS 6
#define ROUNDS 19
#define LIMIT 1024
static const char *names[ALGS] = {
  "SHA384", "SHA512", "SHA3-384", "SHA3-512", "BLAKE2b512", "SHAKE256"
};
static const unsigned widths[ALGS] = {48, 64, 48, 64, 64, 48};
static EVP_MD *md[ALGS];
static EVP_MD_CTX *ctx;

typedef struct {
  size_t offset;
  unsigned target;
} Fix;

typedef struct {
  Byte *bytes;
  size_t size;
  Fix *fix;
  unsigned count;
  Key key;
  Byte digest[64];
} Item;

typedef struct {
  Item item[2][LIMIT]; /* 48 and 64 bytes */
  unsigned count, links;
  size_t total, min, max;
} Corpus;

static Corpus corpus, changes;
static char path[128];

static void must(int ok, const char *what) {
  if (ok) return;
  fprintf(stderr, "O2 failed at %s\n", what);
  exit(1);
}

static double now(clockid_t clock) {
  struct timespec t;
  must(clock_gettime(clock, &t) == 0, "read timing clock");
  return (double)t.tv_sec * 1e9 + t.tv_nsec;
}

static void length(Item *it, size_t n) {
  do {
    unsigned b = (unsigned)n & 127u;
    n >>= 7;
    it->bytes[it->size++] = (Byte)(b | (n ? 128 : 0));
  } while (n);
}

/* A full key occurs verbatim at each link in traversal order. Check
   the recorded occurrence count and require all targets to precede it. */
static void frame(Item *it, Blob bytes, Link **next, unsigned base, unsigned self, unsigned width) {
  size_t start = it->size;
  size_t pos = 0;
  while (*next && pos < bytes.len) {
    Node *target = (*next)->target;
    size_t i = pos;
    while (i + DB_KEY_BYTES <= bytes.len &&
           memcmp(bytes.data + i, target->key.bytes, DB_KEY_BYTES)) ++i;
    if (i + DB_KEY_BYTES > bytes.len) break;
    memcpy(it->bytes + it->size, bytes.data + pos, i - pos);
    it->size += i - pos;
    unsigned index = base + (unsigned)target->id - 1;
    must(index >= base && index < self, "dependency order");
    Fix *fix = &it->fix[it->count++];
    fix->offset = it->size;
    fix->target = index;
    it->size += width;
    pos = i + DB_KEY_BYTES;
    *next = (*next)->next;
  }
  memcpy(it->bytes + it->size, bytes.data + pos, bytes.len - pos);
  it->size += bytes.len - pos;
  size_t n = it->size - start;
  it->size = start;
  size_t prefix = 1;
  for (size_t k = n; k > 127; k >>= 7) ++prefix;
  memmove(it->bytes + start + prefix, it->bytes + start, n);
  length(it, n);
  for (unsigned i = 0; i < it->count; ++i)
    if (it->fix[i].offset >= start) it->fix[i].offset += prefix;
  it->size += n;
}

static void collect(Corpus *set, Store *s) {
  static const Byte domain[] = "parley.def\0\1";
  unsigned base = set->count;
  for (uint32_t i = 0; i < s->count; ++i) {
    Node *n = &s->nodes[i];
    must(set->count < LIMIT, "corpus limit");
    unsigned links = 0;
    for (Link *l = n->links; l; l = l->next) ++links;
    for (unsigned k = 0; k < 2; ++k) {
      Item *it = &set->item[k][set->count];
      it->bytes = calloc(1, 32 + n->core.len + n->type.len + links * 16u);
      it->fix = calloc(links + 1, sizeof *it->fix);
      must(it->bytes && it->fix, "allocate preimage");
      it->key = n->key;
      it->size = sizeof domain - 1;
      memcpy(it->bytes, domain, it->size);
      Link *l = n->links;
      frame(it, n->core, &l, base, set->count, 48 + k * 16);
      frame(it, n->type, &l, base, set->count, 48 + k * 16);
      must(!l && it->count == links, "canonical references");
    }
    size_t len = set->item[0][set->count].size;
    if (len < set->min || !set->count) set->min = len;
    if (len > set->max) set->max = len;
    set->total += len;
    set->links += links;
    ++set->count;
  }
}

static void checked(const char *file, Corpus *set, int updating) {
  Store s = {0};
  s.op = "add";
  arena_init(&s.arena, (size_t)1 << 30);
  char *text = NULL;
  size_t len = 0;
  int ok = db_open(&s, path, 1, 1) && read_source(&s.arena, file, &text, &len, &s.diag) &&
           read_graph(&s, file, text, len) && write_graph(&s) &&
           sql_exec(&s, "COMMIT", "commit measurement");
  if (!db_close(&s) || !ok) {
    diag_print(&s.diag, stderr);
    must(0, file);
  }
  if (updating) {
    must(s.submitted == 1 && s.m.checked_program == 1 && s.rehashed == 4 && s.laws == 1,
         "one check, four rehashes and one replayed law");
    printf("update: %s checked=1 dependents=%u laws=%u budgets=%u\n",
           file, s.rehashed, s.laws, s.budgets);
  }
  collect(set, &s);
  arena_release(&s.arena);
}

static void pass(Corpus *set, unsigned alg, int check) {
  unsigned width = widths[alg];
  Item *items = set->item[width == 64];
  for (unsigned i = 0; i < set->count; ++i) {
    Item *it = &items[i];
    for (unsigned j = 0; j < it->count; ++j) {
      Fix *f = &it->fix[j];
      memcpy(it->bytes + f->offset, items[f->target].digest, width);
    }
    unsigned len;
    must(EVP_DigestInit_ex(ctx, md[alg], NULL) &&
         EVP_DigestUpdate(ctx, it->bytes, it->size), "digest");
    if (alg == 5) must(EVP_DigestFinalXOF(ctx, it->digest, width), "XOF");
    else must(EVP_DigestFinal_ex(ctx, it->digest, &len) && len == width, "digest size");
    if (check) must(!memcmp(it->digest, it->key.bytes, DB_KEY_BYTES), "SHA-384 reconstruction");
  }
}

static int compare(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static void measure(const char *label, Corpus *set) {
  double sample[ALGS][ROUNDS];
  double cpu[ALGS][ROUNDS];
  unsigned loops = (4096 + set->count - 1) / set->count;
  printf("%s: %u keys, %u references, %zu bytes, min %zu, max %zu\n",
         label, set->count, set->links, set->total, set->min, set->max);
  pass(set, 0, 1);
  for (unsigned round = 0; round < ROUNDS; ++round) {
    for (unsigned j = 0; j < ALGS; ++j) {
      unsigned a = (j + round) % ALGS;
      for (unsigned warm = 0; warm < 8; ++warm) pass(set, a, 0);
      double start = now(CLOCK_MONOTONIC);
      double begin = now(CLOCK_PROCESS_CPUTIME_ID);
      for (unsigned k = 0; k < loops; ++k) pass(set, a, 0);
      double work = now(CLOCK_PROCESS_CPUTIME_ID) - begin;
      double elapsed = now(CLOCK_MONOTONIC) - start;
      must(work > 0 && elapsed > 0, "positive elapsed and process time");
      cpu[a][round] = work / ((double)loops * set->count);
      sample[a][round] = elapsed / ((double)loops * set->count);
    }
  }
  for (unsigned a = 0; a < ALGS; ++a) {
    qsort(sample[a], ROUNDS, sizeof(double), compare);
    qsort(cpu[a], ROUNDS, sizeof(double), compare);
    printf("%s %u bytes wall %.1f ns/key (p25 %.1f p75 %.1f) cpu %.1f (p25 %.1f p75 %.1f)\n",
           names[a], widths[a], sample[a][9], sample[a][4], sample[a][14],
           cpu[a][9], cpu[a][4], cpu[a][14]);
  }
  for (unsigned k = 0; k < 2; ++k) for (unsigned i = 0; i < set->count; ++i) {
    free(set->item[k][i].bytes);
    free(set->item[k][i].fix);
  }
}

int main(void) {
  char dir[] = "build/probe/o2.XXXXXX";
  const char *files[] = {"examples/cells.lang", "examples/entries.lang",
    "examples/laws.lang", "examples/cubical.lang", "examples/safety.lang",
    "examples/monad.lang", "test/s2/labelled.lang", "test/s2/ua-swap.lang"};
  must(mkdtemp(dir) != NULL, "private directory");
  snprintf(path, sizeof path, "%s/parley.db", dir);
  puts(OpenSSL_version(OPENSSL_VERSION));
  ctx = EVP_MD_CTX_new();
  must(ctx != NULL, "digest context");
  for (unsigned i = 0; i < ALGS; ++i) {
    md[i] = EVP_MD_fetch(NULL, names[i], NULL);
    must(md[i] != NULL, names[i]);
  }
  for (size_t i = 0; i < sizeof files / sizeof *files; ++i) {
    checked(files[i], &corpus, 0);
    must(!unlink(path), "remove measured file");
  }
  checked("test/s3/graph.lang", &corpus, 0);
  checked("test/s3/change.lang", &changes, 1);
  must(!unlink(path) && !rmdir(dir), "remove measured graph");
  measure("definitions", &corpus);
  measure("changed graph", &changes);
  for (unsigned i = 0; i < ALGS; ++i) EVP_MD_free(md[i]);
  EVP_MD_CTX_free(ctx);
  return 0;
}
