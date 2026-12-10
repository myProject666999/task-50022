/* Concurrency and error-contract tests from the spec. */
#include "fjson.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int failures;

#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } } while (0)

/* NaN/Inf must report the earliest offending index regardless of threading. */
static void test_bad_index_contract(void)
{
    size_t n = 1000000;
    double *v = malloc(n * sizeof *v);
    for (size_t i = 0; i < n; i++)
        v[i] = 1.0;
    v[123456] = NAN;
    v[999999] = INFINITY;
    size_t bad = 0;
    size_t need;
    int rc = fjson_dump_d64(v, n, NULL, 0, &need, &bad);
    CHECK(rc == FJSON_E_NAN && bad == 123456, "serial earliest NaN index");

    v[123456] = 1.0;
    rc = fjson_dump_d64(v, n, NULL, 0, &need, &bad);
    CHECK(rc == FJSON_E_INFINITY && bad == 999999, "serial earliest Inf index");

    for (unsigned t = 1; t <= 16; t++) {
        v[123456] = NAN;
        rc = fjson_dump_d64_mt(v, n, NULL, 0, &need, &bad, t);
        CHECK(rc == FJSON_E_NAN && bad == 123456, "mt NaN index thread count");
        v[123456] = 1.0;
        rc = fjson_dump_d64_mt(v, n, NULL, 0, &need, &bad, t);
        CHECK(rc == FJSON_E_INFINITY && bad == 999999, "mt Inf index");
    }

    /* On error no partial text is produced (out_len reset, call stays clean). */
    size_t cap = FJSON_D64_BUF_CAP(n);
    char *buf = malloc(cap);
    v[123456] = NAN;
    rc = fjson_dump_d64(v, n, buf, cap, &need, &bad);
    CHECK(rc == FJSON_E_NAN && need == 0, "error reports zero length");
    free(buf);
    free(v);
}

/* MT output must be byte-identical to the serial output, contiguous, ordered. */
static void test_mt_identity(void)
{
    size_t n = 2000000;
    double *v = malloc(n * sizeof *v);
    uint64_t st = 0xabcdef;
    for (size_t i = 0; i < n; i++) {
        st ^= st << 13; st ^= st >> 7; st ^= st << 17;
        double d; memcpy(&d, &st, 8);
        v[i] = (isnan(d) || isinf(d)) ? 1.0 : d;
    }
    size_t cap = FJSON_D64_BUF_CAP(n);
    char *serial = malloc(cap), *parallel = malloc(cap);
    size_t ls, lp;
    int r1 = fjson_dump_d64(v, n, serial, cap, &ls, NULL);
    CHECK(r1 == FJSON_OK, "serial dump ok");
    for (unsigned t = 2; t <= 16; t++) {
        int r2 = fjson_dump_d64_mt(v, n, parallel, cap, &lp, NULL, t);
        CHECK(r2 == FJSON_OK && lp == ls, "mt length matches serial");
        CHECK(memcmp(serial, parallel, ls) == 0, "mt bytes match serial");
    }
    free(serial); free(parallel); free(v);
}

/* Buffer contract: exact need returned; undersized buffer never overflows. */
static void test_buffer_contract(void)
{
    double v[8] = {0.1, 1.5, 1e100, 100.0, 0.000001, 1e-7, 2.5, 3.14159};
    size_t need = 0;
    int rc = fjson_dump_d64(v, 8, NULL, 0, &need, NULL);
    CHECK(rc == FJSON_E_RANGE && need > 0, "null buffer reports need");

    /* Guard-band: allocate exactly need and also need-1 with canaries. */
    char *exact = malloc(need);
    rc = fjson_dump_d64(v, 8, exact, need, &(size_t){0}, NULL);
    CHECK(rc == FJSON_OK && exact[0] == '[' && exact[need - 1] == ']',
          "exact-fit buffer works");

    size_t guard = need + 16;
    char *small = malloc(guard);
    memset(small, 0x7a, guard);
    rc = fjson_dump_d64(v, 8, small, need - 1, &(size_t){0}, NULL);
    CHECK(rc == FJSON_E_RANGE, "undersized rejected");
    int canary_ok = 1;
    for (size_t i = need - 1; i < guard; i++)
        if ((unsigned char)small[i] != 0x7a) canary_ok = 0;
    CHECK(canary_ok, "no write past declared buffer size");
    free(exact); free(small);
}

/* Many threads on disjoint arrays concurrently: one thread's NaN must not
 * disturb the others. */
typedef struct {
    const double *v;
    size_t n;
    int expect_rc;
    int got_rc;
} worker_arg;

static void *worker(void *a)
{
    worker_arg *w = a;
    size_t cap = FJSON_D64_BUF_CAP(w->n);
    char *buf = malloc(cap);
    size_t need;
    w->got_rc = fjson_dump_d64(w->v, w->n, buf, cap, &need, NULL);
    free(buf);
    return NULL;
}

static void test_thread_isolation(void)
{
    enum { T = 24, N = 50000 };
    pthread_t th[T];
    worker_arg args[T];
    for (int i = 0; i < T; i++) {
        double *v = malloc(N * sizeof *v);
        for (size_t j = 0; j < N; j++)
            v[j] = (double)(j + 1) / 100.0;
        args[i].v = v;
        args[i].n = N;
        args[i].expect_rc = FJSON_OK;
        if (i == 7) {
            v[10] = NAN;
            args[i].expect_rc = FJSON_E_NAN;
        }
    }
    for (int i = 0; i < T; i++)
        pthread_create(&th[i], NULL, worker, &args[i]);
    for (int i = 0; i < T; i++)
        pthread_join(th[i], NULL);
    for (int i = 0; i < T; i++) {
        CHECK(args[i].got_rc == args[i].expect_rc, "thread isolation result");
        free((void *)args[i].v);
    }
}

int main(void)
{
    test_bad_index_contract();
    test_mt_identity();
    test_buffer_contract();
    test_thread_isolation();
    if (failures) {
        printf("concurrency/contract: %d FAILURES\n", failures);
        return 1;
    }
    puts("concurrency/contract: OK");
    return 0;
}
