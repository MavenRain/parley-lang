/* The SDK can start this same file as its bounded Codex transport.
   The interpreter, two constants and launcher are all checked bytes. */
#include "flow.h"
#include "target.h"

#include <fcntl.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern const unsigned char launcher_source[];
extern const size_t launcher_source_len;

static const char prefix[] = "#!/opt/homebrew/bin/node --experimental-wasm-jspi\n"
                             "const wasmBase64 = '";
static const char middle[] = "';\nconst moduleSHA384 = '";
static const char suffix[] = "';\n";

static int fingerprint(const unsigned char *bytes, size_t n, char hash[97]) {
  unsigned char digest[EVP_MAX_MD_SIZE];
  unsigned int len;
  const char *hex = "0123456789abcdef";
  if (!EVP_Digest(bytes, n, digest, &len, EVP_sha384(), NULL) || len != 48) return 0;
  for (unsigned k = 0; k < len; ++k) {
    hash[k * 2] = hex[digest[k] >> 4];
    hash[k * 2 + 1] = hex[digest[k] & 15];
  }
  hash[96] = 0;
  return 1;
}

static int render(FILE *out, const unsigned char *body, size_t n, const char *hash) {
  return fputs(prefix, out) >= 0 && fwrite(body, 1, n, out) == n &&
         fputs(middle, out) >= 0 && fputs(hash, out) >= 0 && fputs(suffix, out) >= 0 &&
         fwrite(launcher_source, 1, launcher_source_len, out) == launcher_source_len;
}

/* Create a new path only. A refused build cannot truncate an input or
   follow a symlink. The scanner never evaluates the supplied program. */
static int publish(const char *path, const unsigned char *body, size_t n, const char *hash) {
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
  if (fd < 0) return 0;
  FILE *out = fdopen(fd, "wb");
  int ok = out && render(out, body, n, hash) && !fflush(out) && !fchmod(fd, 0700);
  if (out) ok = fclose(out) == 0 && ok;
  else close(fd);
  if (!ok) unlink(path);
  return ok;
}

static int expect(FILE *in, const void *want, size_t n) {
  const unsigned char *p = want;
  unsigned char buf[4096];
  while (n) {
    size_t m = n > sizeof buf ? sizeof buf : n;
    if (fread(buf, 1, m, in) != m || memcmp(buf, p, m)) return 0;
    p += m;
    n -= m;
  }
  return 1;
}

/* Match canonical base64 too. Decode the bytes read from disk and apply
   the independent reader to those bytes before allowing extraction. */
static int inspect(const Flow *f, const char *path, const unsigned char *canonical,
                   size_t n, const char *hash, unsigned char *bytes, size_t size) {
  struct stat st;
  int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW);
  if (fd < 0) return 0;
  if (fstat(fd, &st) || !S_ISREG(st.st_mode) || (st.st_mode & 07777) != 0700 ||
      st.st_uid != geteuid()) {
    close(fd);
    return 0;
  }
  FILE *in = fdopen(fd, "rb");
  if (!in) {
    close(fd);
    return 0;
  }
  unsigned char *encoded = malloc(n+1);
  int ok = encoded && expect(in, prefix, sizeof prefix - 1) &&
           fread(encoded, 1, n, in) == n && !memcmp(encoded, canonical, n) &&
           expect(in, middle, sizeof middle - 1) && expect(in, hash, 96) &&
           expect(in, suffix, sizeof suffix - 1) &&
           expect(in, launcher_source, launcher_source_len) && fgetc(in) == EOF && !ferror(in);
  if (fclose(in)) ok = 0;
  if (ok) {
    encoded[n] = 0;
    int len = EVP_DecodeBlock(bytes, encoded, (int)n);
    size_t padding = (canonical[n-1] == '=') + (canonical[n-2] == '=');
    ok = len > 0 && (size_t)len == size + padding && target_flow_scan(f, bytes, size);
  }
  free(encoded);
  return ok;
}

int flow_file(Machine *m, const Flow *f, const char *path, int scan, int bytes, FILE *reply) {
  size_t size = 0;
  unsigned char *binary = NULL;
  char hash[97];
  if (!target_flow_module(f, &binary, &size))
    return diag_fail(m->diag, "WASM_SCAN", m->def, "cannot verify the module") + 1;
  size_t n = 4 * ((size + 2) / 3);
  unsigned char *body = malloc(n + 1);
  /* DecodeBlock writes a final full triple even for a padded input. */
  unsigned char *readback = scan ? malloc(size + 2) : NULL;
  int status = 0;
  if (!body || (scan && !readback)) {
    status = diag_fail(m->diag, "OOM", m->def, "no room for the executable") + 1;
  } else if (!fingerprint(binary, size, hash) ||
             EVP_EncodeBlock(body, binary, (int)size) != (int)n) {
    status = diag_fail(m->diag, "WASM_SCAN", m->def, "cannot encode the module") + 1;
  } else if (scan) {
    if (!inspect(f, path, body, n, hash, readback, size))
      status = diag_fail(m->diag, "WASM_SCAN", m->def, "expected the checked executable") + 1;
    else if (bytes ? fwrite(readback, 1, size, stdout) != size : puts("ok") == EOF)
      status = diag_fail(m->diag, "IO", m->def, "cannot write scan result") + 2;
  } else if (reply) {
    if (!render(reply, body, n, hash))
      status = diag_fail(m->diag, "IO_SIZE", m->def, "launcher exceeds reply limit") + 2;
  } else if (!publish(path, body, n, hash)) {
    status = diag_fail(m->diag, "IO", m->def, "cannot create a new file at '%s'", path) + 2;
  }
  free(body);
  free(binary);
  free(readback);
  return status;
}
