/* Optional, offline input to docs/TOKENS.md. Use the installed tokenizer
   through its C binding. Never evaluate the files being measured. */
#define _POSIX_C_SOURCE 200809L
#include <Python.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CAP (1u << 20)

/* cl100k_base, tiktoken_ext/openai_public.py in tiktoken 0.13.0. */
static const char digest[] = "223921b76ee99bde995b7ff738513eef100fb51d18c93597a113bcffe865b2a7";
static const char pattern[] =
  "'(?i:[sdmt]|ll|ve|re)|[^\\r\\n\\p{L}\\p{N}]?+\\p{L}++|\\p{N}{1,3}+|"
  " ?[^\\s\\p{L}\\p{N}]++[\\r\\n]*+|\\s++$|\\s*[\\r\\n]|\\s+(?!\\S)|\\s";

static PyObject *tokenizer(const char *path) {
  PyObject *api = PyImport_ImportModule("tiktoken");
  PyObject *version = api ? PyObject_GetAttrString(api, "__version__") : NULL;
  PyObject *enc = NULL;
  if (version && !PyUnicode_CompareWithASCIIString(version, "0.13.0")) {
    PyObject *loader = PyImport_ImportModule("tiktoken.load");
    /* In 0.13.0 the uncached read returns before the expected_hash check.
       Validate the supplied rank file explicitly before parsing it. */
    PyObject *data = loader ? PyObject_CallMethod(loader, "read_file", "s", path) : NULL;
    PyObject *match = data ? PyObject_CallMethod(loader, "check_hash", "Os", data, digest) : NULL;
    PyObject *ranks = match == Py_True ?
      PyObject_CallMethod(loader, "load_tiktoken_bpe", "ss", path, digest) : NULL;
    Py_XDECREF(match);
    Py_XDECREF(data);
    PyObject *core = ranks ? PyImport_ImportModule("tiktoken._tiktoken") : NULL;
    PyObject *special = core ? PyDict_New() : NULL;
    if (special) enc = PyObject_CallMethod(core, "CoreBPE", "OOs", ranks, special, pattern);
    Py_XDECREF(special);
    Py_XDECREF(core);
    Py_XDECREF(ranks);
    Py_XDECREF(loader);
  }
  Py_XDECREF(version);
  Py_XDECREF(api);
  return enc;
}

static Py_ssize_t count(PyObject *enc, const char *text, size_t len) {
  PyObject *s = PyUnicode_DecodeUTF8(text, (Py_ssize_t)len, "strict");
  PyObject *tokens = s ? PyObject_CallMethod(enc, "encode_ordinary", "O", s) : NULL;
  Py_ssize_t n = tokens ? PyList_Size(tokens) : -1;
  Py_XDECREF(tokens);
  Py_XDECREF(s);
  return n;
}

typedef struct {
  size_t bytes;
  Py_ssize_t tokens;
} Measure;

/* Preserve the complete nonblank code lines, including indentation and LF.
   Five numbered headings split the shared setup from the workflow rows. */
static int measure(PyObject *enc, const char *file, const char *prefix, Measure rows[7]) {
  static char source[CAP + 1], code[CAP];
  size_t start[7] = {0}, used = 0, section = 0;
  FILE *f = fopen(file, "rb");
  if (!f) return 0;
  size_t size = fread(source, 1, sizeof source, f);
  int good = !ferror(f);
  if (fclose(f) || !good || size > CAP || memchr(source, 0, size)) return 0;
  source[size] = 0;
  for (char *line = source; *line;) {
    char *lf = strchr(line, '\n');
    if (!lf) return 0;
    size_t len = (size_t)(lf - line) + 1;
    if (!strncmp(line, "-- Checked schedule data", 24)) break;
    if (!strncmp(line, prefix, strlen(prefix))) {
      const char *p = line + strlen(prefix);
      if (p[0] >= '0' && p[0] <= '9' && p[1] == '.') {
        if (section == 5 || p[0] != '1' + (int)section) return 0;
        start[++section] = used;
      }
    } else if (len > 1) {
      memcpy(code + used, line, len);
      used += len;
    }
    line = lf + 1;
  }
  if (section != 5) return 0;
  start[6] = used;
  for (size_t i = 0; i < 7; ++i) {
    size_t offset = i == 6 ? 0 : start[i];
    size_t n = i == 6 ? used : start[i+1] - offset;
    rows[i] = (Measure){n, count(enc, code + offset, n)};
    if (rows[i].tokens <= 0) return 0;
  }
  return 1;
}

static int table(PyObject *enc) {
  static const char *names[] = {"Shared", "One prompt", "Retry", "Fan-out", "Race", "Dialog", "Combined"};
  static const char *files[] = {"examples/skill/review.lang", "probe/tokens/py.txt", "probe/tokens/rs.txt"};
  static const char *prefixes[] = {"-- ", "# ", "// "};
  Measure rows[3][7];
  if (count(enc, "hello world", 11) != 2 || count(enc, "2 + 2 = 4", 9) != 7 ||
      count(enc, "antidisestablishmentarianism", 28) != 6) return 0;
  for (size_t i = 0; i < 3; ++i) {
    if (!measure(enc, files[i], prefixes[i], rows[i])) {
      fprintf(stderr, "cannot measure %s\n", files[i]);
      return 0;
    }
  }
  puts("| Scope | Parley | Python | Rust |");
  puts("|---|---:|---:|---:|");
  for (size_t i = 0; i < 7; ++i) {
    printf("| %s |", names[i]);
    for (size_t j = 0; j < 3; ++j)
      printf(" %zu / %zd |", rows[j][i].bytes, rows[j][i].tokens);
    putchar('\n');
  }
  return !fflush(stdout) && !ferror(stdout);
}

int main(int argc, char **argv) {
  struct stat st;
  if (argc != 2 || !argv[1][0] || strstr(argv[1], "://") ||
      stat(argv[1], &st) || !S_ISREG(st.st_mode) || st.st_size != 1681126) {
    fputs("pass a local cl100k_base rank file with RANKS=PATH\n", stderr);
    return 2;
  }
  /* The empty cache setting reads the supplied file directly. */
  if (setenv("TIKTOKEN_CACHE_DIR", "", 1)) return 2;
  PyConfig cfg;
  PyConfig_InitIsolatedConfig(&cfg);
  cfg.write_bytecode = 0;
  PyStatus status = Py_InitializeFromConfig(&cfg);
  PyConfig_Clear(&cfg);
  if (PyStatus_Exception(status)) return 2;
  PyObject *enc = tokenizer(argv[1]);
  int ok = enc && table(enc);
  if (PyErr_Occurred()) PyErr_Print();
  if (!ok) fputs("check tiktoken 0.13.0, the pinned rank file and inputs\n", stderr);
  Py_XDECREF(enc);
  return Py_FinalizeEx() || !ok ? 1 : 0;
}
