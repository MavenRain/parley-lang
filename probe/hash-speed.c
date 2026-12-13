/* Compare definition keys on the TinyCC host. No workflow or SDK traffic.
 * Each size includes a synthetic Core payload plus full dependency keys.
 * The four shapes use the same number of operations. Rotate the order.
 */
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { NALG = 6, NSIZE = 4, RUNS = 19, REPS = 4096 };
static const int body[NSIZE] = { 64, 384, 1792, 7680 };
static const int deps[NSIZE] = { 1, 2, 4, 8 };
static const char *names[NALG] = {
    "SHA384", "SHA512", "SHA3-384", "SHA3-512", "BLAKE2b512", "SHAKE256"
};
static const unsigned int widths[NALG] = { 48, 64, 48, 64, 64, 48 };
static unsigned char data[8192], out[EVP_MAX_MD_SIZE];
static double sample[NALG][NSIZE + 1][RUNS];

static double seconds(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) exit(2);
    return t.tv_sec + 1e-9 * t.tv_nsec;
}

static void digest(EVP_MD_CTX *ctx, const EVP_MD *md, int alg, int n) {
    unsigned int got;
    if (!EVP_DigestInit_ex(ctx, md, NULL) ||
        !EVP_DigestUpdate(ctx, data, n)) exit(3);
    if (alg == NALG - 1) {
        if (!EVP_DigestFinalXOF(ctx, out, widths[alg])) exit(4);
    } else if (!EVP_DigestFinal_ex(ctx, out, &got) || got != widths[alg]) {
        exit(5);
    }
}

static int order(const void *x, const void *y) {
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

int main(void) {
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    EVP_MD *md[NALG];
    int i, j, k, a, r;
    if (!ctx) return 1;
    puts(OpenSSL_version(OPENSSL_VERSION));
    for (i = 0; i < (int)sizeof data; ++i) data[i] = (unsigned char)i;
    for (a = 0; a < NALG; ++a) {
        md[a] = EVP_MD_fetch(NULL, names[a], NULL);
        if (!md[a]) return 1;
        digest(ctx, md[a], a, 0);
        printf("%s empty ", names[a]);
        for (i = 0; i < (int)widths[a]; ++i) printf("%02x", out[i]);
        putchar('\n');
    }
    for (r = 0; r < RUNS; ++r) {
        for (j = 0; j < NALG; ++j) {
            a = (j + r) % NALG;
            for (k = 0; k < NSIZE; ++k) {
                int n = body[k] + deps[k] * widths[a];
                double start, ns;
                if (n < 0 || (size_t)n > sizeof data) return 6;
                for (i = 0; i < 64; ++i) digest(ctx, md[a], a, n);
                start = seconds();
                for (i = 0; i < REPS; ++i) {
                    data[0] = (unsigned char)i;
                    digest(ctx, md[a], a, n);
                }
                ns = (seconds() - start) * 1e9 / REPS;
                sample[a][k][r] = ns;
                sample[a][NSIZE][r] += ns / NSIZE;
            }
        }
    }
    puts("median ns/key: algorithm bytes small medium large largest mean-of-four");
    for (a = 0; a < NALG; ++a) {
        printf("%s %u", names[a], widths[a]);
        for (k = 0; k <= NSIZE; ++k) {
            qsort(sample[a][k], RUNS, sizeof(double), order);
            printf(" %.1f", sample[a][k][RUNS / 2]);
        }
        putchar('\n');
        EVP_MD_free(md[a]);
    }
    EVP_MD_CTX_free(ctx);
    return 0;
}
